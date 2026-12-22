#!/usr/bin/env python3
# SPDX-License-Identifier: BSD-3-Clause
"""Match XR callbacks to submission and retirement in the unsplit benchmark."""
import argparse
from collections import defaultdict
import json
from pathlib import Path
from statistics import mean

from dawn_submit import batches, gpu_thread, wire_calls
from fence_report import quantiles, report


def overlap(events, lines, window, trim=0):
    lo, hi = window[0]+round(trim*1000), window[1]
    if trim < 0 or lo >= hi:
        raise ValueError('Invalid trim')
    tid = gpu_thread(events)
    rows = sorted((r for r in batches(lines, (lo, hi), tid) if lo <= r.get('queued', -1) < hi),
                  key=lambda r: r['queued'])
    work = [r for r in rows if r['mine']]
    xr = [r for r in rows if r['owner'] == 'OpenXrRenderLoo']
    calls = list(wire_calls(events, work, (lo, hi), tid))
    names = {'ExecuteRAFCallbacks', 'requestAnimationFrame', 'DelayedGetFrameData',
             'xrEndFrame', 'xrWaitFrame', 'OpenXrRenderLoop::SendFrameData'}
    selected = sorted((e for e in events if e['name'] in names and lo <= e['ts'] < hi),
                      key=lambda e: e['ts'])
    starts = [e['ts'] for e in selected if e['name'] == 'ExecuteRAFCallbacks']
    for kinds in [('ExecuteRAFCallbacks', 'requestAnimationFrame'),
                  ('xrEndFrame', 'xrWaitFrame', 'OpenXrRenderLoop::SendFrameData', 'DelayedGetFrameData')]:
        if len({(e['pid'], e['tid']) for e in selected if e['name'] in kinds}) != 1:
            raise ValueError('Need one renderer and one XR loop')
    result = defaultdict(list)
    used = inside = 0
    previous = None
    for a, b in zip(starts, starts[1:]):
        prior, previous = previous, None
        trace = defaultdict(list)
        for e in selected:
            if a <= e['ts'] < b:
                trace[e['name']].append(e)
        if any(len(trace[k]) != 1 or 'dur' not in trace[k][0] or
               trace[k][0]['ts']+trace[k][0]['dur'] > b
               for k in names if k != 'DelayedGetFrameData'):
            continue
        wire = [(e, jobs) for e, jobs in calls if a <= e['ts'] < b]
        queued = [r for r in work if a <= r['queued'] < b]
        xr_jobs = [r for r in xr if a <= r['queued'] < b]
        if (len(xr_jobs) != 1 or len(queued) != 3 or
                [len(jobs) for _, jobs in wire] != [2, 0, 1] or
                any(e['ts']+e['dur'] > b for e, _ in wire)):
            continue
        delay = trace['DelayedGetFrameData']
        if delay:
            if ([e['ph'] for e in delay] != ['b', 'e'] or not delay[0].get('id2')
                    or delay[0]['id2'] != delay[1].get('id2')):
                continue
            result['delayed_get_frame'].append(delay[1]['ts']-delay[0]['ts'])
        end = trace['xrEndFrame'][0]
        done = end['ts']+end['dur']
        returned = a+trace['ExecuteRAFCallbacks'][0]['dur']
        decoding = wire[0][0]['ts']
        draw = queued[1]['queued']
        used += 1
        inside += int(end['ts'] <= xr_jobs[0]['queued'] < done)
        result['request_minus_end'].append(trace['requestAnimationFrame'][0]['ts']-done)
        result['wait_minus_end'].append(trace['xrWaitFrame'][0]['ts']-done)
        result['next_callback_minus_end'].append(b-done)
        result['decode_minus_callback_return'].append(decoding-returned)
        result['draw_queue_minus_decode'].append(draw-decoding)
        if prior is not None:
            for label, timestamp in [('callback', a), ('callback_return', returned),
                                     ('decode', decoding), ('draw_queue', draw)]:
                result[label+'_minus_prior_xr_retire'].append(timestamp-prior)
        previous = xr_jobs[0]['retired']
    if not used:
        raise ValueError('No unambiguous unsplit XR cycles')
    return dict(window_us=[lo, hi], candidates=len(starts)-1, complete=used,
                queued_inside_end=inside, ms={
                    name: dict(n=len(xs), negative=sum(x < 0 for x in xs),
                               mean=round(mean(xs)/1000, 3),
                               p50_p95_max=quantiles(x/1000 for x in xs))
                    for name, xs in result.items()})


if __name__ == '__main__':
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument('chrome', type=Path)
    ap.add_argument('kernel', type=Path)
    ap.add_argument('--trim-ms', type=float, default=0)
    args = ap.parse_args()
    events = [json.loads(line) for line in args.chrome.read_text().splitlines()]
    lines = args.kernel.read_text().splitlines()
    window = report(events, lines)['window_us']
    print(json.dumps(overlap(events, lines, window, args.trim_ms), indent=2))
