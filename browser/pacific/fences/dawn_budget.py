#!/usr/bin/env python3
# SPDX-License-Identifier: BSD-3-Clause
"""Estimate a GPU time budget for the unsplit Pacific WebGPU benchmark."""
import argparse
import json
from pathlib import Path
from statistics import mean

from dawn_submit import gpu_thread, batches, wire_calls
from fence_report import report


def cost(job, warps):
    """Drop only intervals nested on the GPU and retirement clocks."""
    inner = sorted((w['start'], w['stop']) for w in warps
                   if w['ring'] != job['ring'] and w['priority'] < job['priority']
                   and job['submitted'] <= w['retired'] <= job['retired']
                   and job['start'] <= w['start'] < w['stop'] <= job['stop'])
    ticks, cursor = 0, job['start']
    for start, stop in inner:
        ticks += max(0, stop-max(start, cursor))
        cursor = max(cursor, stop)
    return (job['ticks']-ticks)/19200


def model(parts, hz, fps):
    def scenario(stat):
        warp = stat(parts['warp'])
        app = sum(stat(seq) for name, seq in parts.items() if name != 'warp')
        free = max(0, 1000-warp*hz)
        if not app or hz <= 0 or fps <= 0:
            raise ValueError('Expected positive app cost and target frequencies')
        return dict(app_ms=round(app, 3), warp_ms=round(warp, 3),
                    budget_ms=round(free/fps, 3), excess_ms=round(app-free/fps, 3),
                    no_idle_fps=round(free/app, 3))

    def percentile(p):
        return lambda xs: sorted(xs)[int((len(xs)-1)*p)]

    if any(not xs for xs in parts.values()):
        raise ValueError('Missing workload class, check wire sizes and context')
    return dict(stages={name: dict(n=len(xs), mean_ms=round(mean(xs), 3))
                        for name, xs in parts.items()},
                mean=scenario(mean), p25_mix=scenario(percentile(.25)),
                p50_mix=scenario(percentile(.50)), p75_mix=scenario(percentile(.75)))


def budget(events, lines, window, warp_ctx, trim, hz=72, fps=37, draw=2520, extra=848):
    tid = gpu_thread(events)
    start, stop = window[0]+round(trim*1000), window[1]
    if trim < 0 or stop <= start:
        raise ValueError('Invalid start offset')
    rows = sorted((r for r in batches(lines, window, tid) if start <= r.get('queued', -1) < stop),
                  key=lambda r: r['queued'])
    if any('ticks' not in r or 'ring' not in r for r in rows):
        raise ValueError('Need monotonic GPU ticks with ring and priority')
    warps = [r for r in rows if r['ctx'] == warp_ctx]
    xr = [r for r in rows if r['owner'] == 'OpenXrRenderLoo']
    mine = [r for r in rows if r['mine']]
    if any(r['mine'] or r in xr for r in warps):
        raise ValueError('Warp context must be separate from browser')
    stages = dict(warp=[w['ticks']/19200 for w in warps],
                  xr=[cost(r, warps) for r in xr], small=[], large=[], extra=[])
    joined = 0
    for e, jobs in wire_calls(events, mine, (start, stop), tid):
        size = e['args']['bytes']
        if size == draw and len(jobs) == 2:
            stages['small'].append(cost(jobs[0], warps))
            stages['large'].append(cost(jobs[1], warps))
        elif size == extra and len(jobs) == 1:
            stages['extra'].append(cost(jobs[0], warps))
        else:
            continue
        joined += len(jobs)
    if len(xr) < 2:
        raise ValueError('Not enough XR submissions')
    return dict(window_us=[start, stop], target_hz=hz, target_fps=fps,
                warp_context=warp_ctx, warp_rate=len(warps)*1e6/(stop-start),
                draw_bytes=draw, extra_bytes=extra, other_gpu_main=len(mine)-joined,
                other_contexts=len(rows)-len(warps)-len(xr)-len(mine),
                representative=model(stages, hz, fps),
                all_per_xr=model(dict(warp=stages['warp'], xr=stages['xr'],
                                      browser=[sum(cost(x, warps) for x in mine)/len(xr)]),
                                 hz, fps)['mean'])


if __name__ == '__main__':
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument('chrome', type=Path)
    ap.add_argument('kernel', type=Path)
    ap.add_argument('--warp-context', type=int, required=True)
    ap.add_argument('--trim-ms', type=float, default=0)
    ap.add_argument('--hz', type=float, default=72)
    ap.add_argument('--fps', type=float, default=37)
    ap.add_argument('--draw-bytes', type=int, default=2520)
    ap.add_argument('--extra-bytes', type=int, default=848)
    args = ap.parse_args()
    events = [json.loads(line) for line in args.chrome.read_text().splitlines()]
    lines = args.kernel.read_text().splitlines()
    span = report(events, lines)['window_us']
    print(json.dumps(budget(events, lines, span, args.warp_context, args.trim_ms,
                            args.hz, args.fps, args.draw_bytes, args.extra_bytes), indent=2))
