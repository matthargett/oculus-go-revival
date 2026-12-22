#!/usr/bin/env python3
# SPDX-License-Identifier: BSD-3-Clause
"""Split complete Chromium XR cycles and measure nested KGSL hardware timestamps."""
import argparse
from collections import defaultdict, namedtuple
import json
from pathlib import Path
import re
from statistics import mean

from fence_report import BATCH, quantiles, report

WALL = ('wait_input', 'input_pose', 'pose_send', 'send_token',
        'token', 'token_end', 'end', 'end_wait')
STAGES = {'xrWaitFrame': 'wait', 'GetInputState': 'input', 'GetViewerPose': 'pose',
          'OpenXrRenderLoop::SendFrameData': 'send', 'xrEndFrame': 'end'}
RETIRE = re.compile(r'ctx_prio=(\d+) .*?start=(\d+) retire=(\d+) rb_id=(\d+)')
Interval = namedtuple('Interval', 'ctx prio ring start stop submitted retired')


def cycle_points(events):
    frames, accepted = [], []
    ids = {(e['pid'], e['tid']) for e in events if e['name'] == 'xrWaitFrame'}
    if len(ids) != 1:
        raise ValueError('Need one OpenXR frame thread')
    for e in sorted(events, key=lambda e: e['ts']):
        if (e['pid'], e['tid']) not in ids:
            continue
        stage = STAGES.get(e['name'])
        if e['name'] == 'OpenXrRenderLoop::WaitSyncToken':
            stage = 'token' + e['ph']
        if stage == 'wait':
            frames.append({})
        if not frames or not stage:
            continue
        f = frames[-1]
        if stage in f:
            f['duplicate'] = True
        f[stage] = e

    for f, nxt in zip(frames, frames[1:]):
        keys = ('wait', 'input', 'pose', 'send', 'tokenb', 'tokene', 'end')
        if 'duplicate' in f or any(k not in f for k in keys):
            continue
        if f['tokenb']['id2'] != f['tokene']['id2']:
            continue
        points = [f[k]['ts'] for k in keys]
        points.extend((f['end']['ts'] + f['end']['dur'], nxt['wait']['ts']))
        if points != sorted(points):
            continue
        accepted.append(points)
    return len(frames)-1, accepted


def cycles(events):
    candidates, accepted = cycle_points(events)
    raf = [e for e in events if e['name'] == 'requestAnimationFrame' and 'dur' in e]
    segments = defaultdict(list)
    for points in accepted:
        segments['cycle'].append(points[-1] - points[0])
        for name, a, b in zip(WALL, points, points[1:]):
            segments[name].append(b-a)
        callbacks = [e for e in raf if points[3] <= e['ts'] <= e['ts'] + e['dur'] <= points[4]]
        if len(callbacks) == 1:
            cb = callbacks[0]
            segments['send_raf'].append(cb['ts']-points[3])
            segments['raf'].append(cb['dur'])
            segments['raf_token'].append(points[4]-cb['ts']-cb['dur'])
    if not segments:
        raise ValueError('No complete XR cycles')
    return {'candidate_cycles': candidates, 'ms': {
        k: dict(n=len(v), mean=round(mean(v)/1000, 3),
                p50_p95_max=quantiles(x/1000 for x in v)) for k, v in segments.items()}}


def thread_costs(events):
    """Whole spans between first and last frame start, per candidate cycle."""
    starts = sorted(e['ts'] for e in events if e['name'] == 'xrWaitFrame')
    if len(starts) < 2:
        raise ValueError('Need consecutive frame starts')
    threads = {(e['pid'], e['tid']): e['args']['name'] for e in events
               if e['name'] == 'thread_name'}
    stages = {'WebGPU', 'Scheduler::RunTask', 'CommandBuffer::Flush', 'OnFrame',
              'GpuChannelHost::VerifyFlush', 'ExecuteRAFCallbacks', 'requestAnimationFrame',
              'BeginFrame', 'xrEndFrame', 'GraphicsBinding Render', 'GetInputState'}
    groups = defaultdict(list)
    for e in events:
        if e['name'] not in stages or 'tdur' not in e or 'dur' not in e:
            continue
        if e['ts'] < starts[0] or e['ts'] + e['dur'] > starts[-1]:
            continue
        thread = threads.get((e['pid'], e['tid']))
        if thread in ('CrRendererMain', 'CrGpuMain', 'OpenXrRenderLoop'):
            groups[thread, e['name']].append((e['dur'], e['tdur']))
    result = []
    divisor = 1000 * (len(starts)-1)
    for (thread, stage), rows in sorted(groups.items()):
        wall, cpu = map(sum, zip(*rows))
        result.append(dict(thread=thread, stage=stage, count=len(rows),
                           wall_ms=round(wall/divisor, 3), cpu_ms=round(cpu/divisor, 3),
                           off_cpu_ms=round((wall-cpu)/divisor, 3)))
    return result


def nested(lines, window, tokens):
    # Require containment on both clocks. GPU ticks can reset during idle.
    # A CPU retirement timestamp alone is insufficient to join distant work.
    submitted, rows = {}, []
    for line in lines:
        m = BATCH.search(line)
        if not m or m[5] == '0':
            continue
        key = m[4], m[5]
        us = round(float(m[2])*1e6)
        if m[3] == 'submitted':
            submitted[key] = us
        if m[3] != 'retired':
            continue
        start = submitted.pop(key, None)
        stamp = RETIRE.search(line)
        if start is None or not stamp:
            continue
        prio, a, b, ring = map(int, stamp.groups())
        if a < b and start <= us:
            rows.append(Interval(m[4], prio, ring, a, b, start, us))
    groups = defaultdict(list)
    for outer in rows:
        if not window[0] <= outer.retired <= window[1]:
            continue
        matches = sorted((e.start, e.stop) for e in rows
                         if e.ring != outer.ring and e.prio < outer.prio
                         and outer.submitted <= e.retired <= outer.retired
                         and outer.start <= e.start and e.stop <= outer.stop)
        ticks = 0
        cursor = outer.start
        for start, stop in matches:
            ticks += max(0, stop - max(start, cursor))
            cursor = max(cursor, stop)
        groups[outer.ctx, outer.prio, outer.ring].append((outer.stop-outer.start, ticks))
    if not groups:
        raise ValueError('No matching GPU intervals')
    summary = []
    for (ctx, priority, ring), values in groups.items():
        total, inside = map(sum, zip(*values))
        divisor = tokens * 19200
        summary.append(dict(id=ctx, priority=priority, ring=ring, intervals=len(values),
                            nested=sum(n > 0 for _, n in values),
                            gross_ms_per_token=round(total/divisor, 3),
                            nested_ms_per_token=round(inside/divisor, 3),
                            residual_ms_per_token=round((total-inside)/divisor, 3)))
    return summary


if __name__ == '__main__':
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument('chrome', type=Path)
    ap.add_argument('kernel', type=Path)
    args = ap.parse_args()
    events = [json.loads(line) for line in args.chrome.read_text().splitlines()]
    kernel = args.kernel.read_text().splitlines()
    result = report(events, kernel)
    result['flow'] = cycles(events)
    result['thread_costs'] = thread_costs(events)
    result['hardware'] = nested(kernel, result['window_us'], result['completed_tokens'])
    print(json.dumps(result, indent=2))
