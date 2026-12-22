#!/usr/bin/env python3
# SPDX-License-Identifier: BSD-3-Clause
"""Separate pre-submit, KGSL queue, ring and execution intervals on Pacific."""
import argparse
from bisect import bisect_left
from collections import defaultdict
import json
from pathlib import Path
import re
from statistics import mean

from dawn_budget import cost
from dawn_submit import batches, gpu_thread, wire_calls
from fence_report import BATCH, report


def distribution(seq):
    values = sorted(seq)
    n = len(values)
    if not n:
        raise ValueError("Missing samples")
    return dict(n=n, mean=round(mean(values), 4), p50=round(values[(n-1)//2], 4),
                p95=round(values[int((n-1)*.95)], 4), maximum=round(values[-1], 4))


def samples(lines):
    # adreno_dispatch.c passes nsecs/1000. adreno_trace.h uses %0lu
    # without a width. Thus time=235.8715 means 235 seconds + 8715 us.
    stamps = {}
    for line in lines:
        m = BATCH.search(line)
        if not m or m[3] != 'submitted' or m[5] == '0':
            continue
        s = re.search(r' ticks=(\d+) time=(\d+)\.(\d{1,6}) ', line)
        if not s:
            raise ValueError('Missing ring time sample')
        key = (int(m[4]), round(float(m[2])*1e6))
        if key in stamps:
            raise ValueError('Repeated submission time within one context')
        ticks, sec, us = map(int, s.groups())
        stamps[key] = (ticks, sec*1000000+us)
    return stamps


def stages(job, stamps, warps):
    # Paired local_clock and RBBM counter before adreno_ringbuffer_wptr().
    # Do not assume ftrace mono and local_clock use identical offsets.
    ticks, local = stamps[job['ctx'], job['submitted']]
    before = job['start']-ticks
    if before < 0 or job['stop'] <= job['start'] or ticks <= 0:
        raise ValueError('Reset, wrap or invalid GPU timing')
    ring = before/19200
    gpu = (job['stop']-job['start'])/19200
    duration = (job['retired']-job['queued'])/1000
    if gpu+ring > duration + .1:
        raise ValueError('GPU interval outside KGSL lifetime')
    exclusive = cost(job, warps)
    return dict(kgsl_queue_to_submit=(job['submitted']-job['queued'])/1000,
                submit_event_minus_pair_clock=(job['submitted']-local)/1000,
                ring_sample_to_start=ring, elapsed_gpu=gpu,
                embedded_warp=gpu-exclusive, gpu_less_embedded_warp=exclusive,
                queue_to_retire_event=duration)


def residence(job, stamps, jobs, warp_ctx):
    """Partition ring snapshot to GPU start using observed running intervals."""
    lo = stamps[job['ctx'], job['submitted']][0]
    hi = job['start']

    def coverage(rows):
        spans = sorted((max(lo, j['start']), min(hi, j['stop'])) for j in rows
                       if j['start'] < hi and j['stop'] > lo)
        occupied = 0
        end = lo
        for a, b in spans:
            occupied += max(0, b-max(a, end))
            end = max(end, b)
        return occupied

    busy = coverage(jobs)
    warp = coverage(j for j in jobs if j['ctx'] == warp_ctx)
    return dict(ring_warp=warp/19200, ring_other=(busy-warp)/19200,
                ring_uncovered=(hi-lo-busy)/19200)


def clock_residual(stamps, jobs):
    # Adjacent paired samples over all contexts. The GPU counter may
    # pause or reset while idle. Never bridge a wrap or backwards jump.
    rows = sorted((r['submitted'], *stamps[r['ctx'], r['submitted']]) for r in jobs)
    delta = []
    for (_,t0,c0),(_,t1,c1) in zip(rows, rows[1:]):
        if t1<=t0 or c1<=c0:
            continue
        delta.append((c1-c0)/1000-(t1-t0)/19200)
    return dict(samples=len(rows), pairs=len(delta),
                skipped=len(rows)-1-len(delta), over_100us=sum(t>.1 for t in delta),
                residual_ms=round(sum(delta),4))


def thread_samples(events, tid):
    stamps = []
    for e in events:
        if e.get('tid') != tid or 'tts' not in e:
            continue
        stamps.append((e['ts'], e['tts']))
        if 'tdur' in e:
            stamps.append((e['ts']+e['dur'], e['tts']+e['tdur']))
    return sorted(stamps)


def wire_intervals(stamps, begin, end, before, queue, submitted, skew):
    """Bound GPU-main CPU time using Chrome thread clocks within this call."""
    samples = stamps[bisect_left(stamps, (begin,)):bisect_left(stamps, (end+1,))]

    def clock(t):
        # Thread CPU time advances monotonically at most one us per us.
        lower = max(c-max(0, u-t) for u, c in samples)-skew
        upper = min(c+max(0, t-u) for u, c in samples)+skew
        if lower > upper:
            raise ValueError('Inconsistent thread-clock anchors')
        return lower, upper

    def bounds(a, b):
        la, ha = clock(a)
        lb, hb = clock(b)
        return max(0, lb-ha), min(b-a, hb-la)

    empty = []
    cursor = before
    for a, b in submitted:
        if a >= queue:
            break
        if a > cursor:
            empty.append((cursor, a))
        cursor = max(cursor, b)
    if cursor < queue:
        empty.append((cursor, queue))
    out = {}
    for label, intervals in [('wire', [(begin, queue)]), ('stage', [(before, queue)]),
                             ('stage_without_submission', empty)]:
        out[label] = sum(b-a for a, b in intervals)/1000
        if samples:
            values = [bounds(a,b) for a,b in intervals]
            out[label+'_cpu_min'] = sum(x[0] for x in values)/1000
            out[label+'_cpu_max'] = sum(x[1] for x in values)/1000
    return out


def analyze(events, lines, window, warp_ctx, trim=0, skew=25):
    lo, hi = window[0]+round(trim*1000), window[1]
    if skew < 0 or trim < 0 or not lo < hi:
        raise ValueError('Invalid window')
    tid = gpu_thread(events)
    traced = list(batches(lines, window, tid))
    if any('start' not in r or 'stop' not in r or 'ctx' not in r for r in traced):
        raise ValueError('Incomplete KGSL event or missing context')
    jobs = sorted((r for r in traced if lo <= r.get('queued', -1) < hi), key=lambda r: r['queued'])
    stamps = samples(lines)
    warps = [r for r in jobs if r['ctx'] == warp_ctx]
    if not warps or any(r['mine'] or r['owner']=='OpenXrRenderLoo' for r in warps):
        raise ValueError('Missing or ambiguous warp context')
    pairs = clock_residual(stamps, jobs)
    if pairs['skipped']:
        raise ValueError('Cannot compare rings across ambiguous clock epochs')
    main = [r for r in jobs if r['mine']]
    loop = [r for r in jobs if r['owner']=='OpenXrRenderLoo']
    calls = list(wire_calls(events, main, (lo, hi), tid))
    groups = defaultdict(lambda: defaultdict(list))
    submitted = sorted((r['submitted'], r['retired']) for r in traced)
    timeline = thread_samples(events, tid)

    def add(label, job):
        metrics = stages(job, stamps, warps)
        metrics.update(residence(job, stamps, traced, warp_ctx))
        for k,v in metrics.items():
            groups[label][k].append(v)

    for r in warps:
        add('warp', r)
    for r in loop:
        add('xr', r)
    for e, batch in calls:
        for i, job in enumerate(batch):
            label = f"{e['args']['bytes']}/{i+1}-of-{len(batch)}"
            add(label, job)
            before = batch[i-1]['queued'] if i else e['ts']
            metrics = wire_intervals(timeline, e['ts'], e['ts']+e['dur'], before,
                                     job['queued'], submitted, skew)
            for name, value in metrics.items():
                groups[label][name].append(value)
    return dict(trim_ms=trim, anchor_skew_us=skew, events=len(jobs), main_jobs=len(main),
                main_matched=sum(len(batch) for _,batch in calls),
                warp_hz=round(len(warps)*1e6/(hi-lo),3),
                cpu_minus_gpu=pairs,
                groups_ms={g:{k:distribution(xs) for k,xs in d.items()} for g,d in groups.items()})


if __name__=='__main__':
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument('chrome', type=Path)
    parser.add_argument('kernel', type=Path)
    parser.add_argument('--warp-context', type=int, required=True)
    parser.add_argument('--trim-ms', type=float, default=0)
    parser.add_argument('--anchor-us', type=int, default=25)
    args=parser.parse_args()
    events=[json.loads(line) for line in args.chrome.read_text().splitlines()]
    lines=args.kernel.read_text().splitlines()
    span=report(events, lines)['window_us']
    print(json.dumps(analyze(events, lines, span, args.warp_context, args.trim_ms, args.anchor_us), indent=2))
