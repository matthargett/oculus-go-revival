#!/usr/bin/env python3
# SPDX-License-Identifier: BSD-3-Clause
"""Causality bounds and non-overlapping intervals for the queue diagnostic."""
import argparse
import json
import math
from collections import defaultdict
from pathlib import Path
from statistics import mean


def stats(xs):
    seq = sorted(xs)
    return dict(n=len(seq), mean=round(mean(seq), 4),
                p50=round(seq[math.ceil(len(seq)*.5)-1], 4),
                p95=round(seq[math.ceil(len(seq)*.95)-1], 4),
                maximum=round(seq[-1], 4))


def analyze(rows, drift_ppm=200, precision_ms=.2, depth=2):
    if depth not in (2, 3) or len(rows)<=depth or len(rows)>1024 or not (0<=drift_ppm<=10000 and 0<=precision_ms<=10):
        raise ValueError('Invalid sample count or timing assumptions')
    drift=drift_ppm/1e6
    sums=defaultdict(list)
    lo,hi=[],[]
    gpu_clock=isinstance(rows[0],list) and len(rows[0])==13
    if any(not isinstance(row, list) or len(row)!=(13 if gpu_clock else 7) or
           not all(type(t) in (int, float) and math.isfinite(t) for t in row) for row in rows):
        raise ValueError('Malformed row')
    for i,r in enumerate(rows):
        frame,request,entry,submit,returned,promise,done=r[:7]
        if not request<=entry<=submit<=returned<=promise<=done:
            raise ValueError('Unordered JS timestamps')
        if gpu_clock:
            first,compute,left,right,second,end=r[7:]
            if not first<=compute<=left<=right<=second<=end:
                raise ValueError('Unordered clock or overlapping passes')
            # Submission precedes GPU execution, which precedes JS notification.
            lo.append(submit-first-precision_ms)
            hi.append(done-end+precision_ms)
        if i+1==len(rows):
            break
        n=rows[i+1]
        if n[0]!=frame+1 or (gpu_clock and n[7]<end) or n[1]<promise or n[6]<done:
            raise ValueError('Non-adjacent rows, same-queue overlap or changed scheduling')
        if gpu_clock:
            sums['ripple'].append(compute-first)
            sums['left'].append(right-left)
            sums['right'].append(end-second)
            sums['between_passes'].append(left-compute+second-right)
            sums['gpu_between_frames'].append(n[7]-end)
            sums['gpu_start_interval'].append(n[7]-first)
        sums['js_submit_through_promise'].append(promise-submit)
        sums['js_promise_to_request'].append(n[1]-promise)
        sums['js_request_to_callback'].append(n[2]-n[1])
        sums['js_callback_to_submit'].append(n[3]-n[2])
        sums['js_submit_interval'].append(n[3]-submit)
        sums['js_submit_to_done'].append(done-submit)
        if i+1>=depth:
            # afterSubmit() requests the next callback once the nth
            # previous frame has left the pending FIFO.
            available=max(rows[i+1-depth][6],promise)
            if available>n[1]:
                raise ValueError('Next request preceded slot availability')
            sums['slot_gate'].append(available-promise)
            sums['available_to_request'].append(n[1]-available)
    # Restrict all five disjoint phases to intervals for which the
    # promise that releases the oldest occupied slot is observable.
    count=len(sums['slot_gate'])
    phases=('js_submit_through_promise','slot_gate','available_to_request',
            'js_request_to_callback','js_callback_to_submit','js_submit_interval')
    summary=dict(depth=depth, ms={k:stats(v) for k,v in sums.items()},
                 complete_intervals_ms={k:stats(sums[k][-count:]) for k in phases},
                 blocked_requests=sum(t>0 for t in sums['slot_gate']))
    if not gpu_clock:
        return summary
    intervals=len(rows)-1
    wall=rows[-1][3]-rows[0][3]
    gpu=rows[-1][7]-rows[0][7]
    # Do not force JS and GPU timestamps into one epoch. For bounded
    # relative clock drift and a nonnegative pause between GPU stamps,
    # propagate the lower bound forward and the upper bound backward.
    lower,upper=lo.copy(),hi.copy()
    common,paused=defaultdict(list),defaultdict(list)
    for i,r in enumerate(rows):
        first=r[7]
        if i:
            lower[i]=max(lower[i],lower[i-1]-(first-rows[i-1][7])*drift)
        j=len(rows)-1-i
        upper[j]+=drift*(rows[j][12]-rows[j][7])
        if i:
            upper[j]=min(upper[j],upper[j+1]+(rows[j+1][7]-rows[j][7])*drift)
        common['min'].append(max(l-abs(first-t[7])*drift for l,t in zip(lo,rows)))
        common['max'].append(min(h+abs(first-t[12])*drift for h,t in zip(hi,rows)))
    paused['min'],paused['max']=lower,upper

    def bounds(limits):
        if any(a>b for a,b in zip(limits['min'],limits['max'])):
            return None
        return dict(min_ms=stats([max(0,l-r[3]+r[7]-precision_ms) for r,l in zip(rows,limits['min'])]),
                    max_ms=stats([h-r[3]+r[7]+precision_ms for r,h in zip(rows,limits['max'])]))

    return dict(summary, cpu_minus_gpu_per_interval_ms=round((wall-gpu)/intervals,4),
                precision_ms=precision_ms, drift_ppm=drift_ppm,
                continuous_submit_to_first=bounds(common),
                pausable_submit_to_first=bounds(paused))


def read(text):
    key=' control-only webgpu/input-selection-benchmark.html '
    report,=[json.loads(line.partition(key)[2]) for line in text.splitlines() if key in line]
    if ('queueTiming' in report)==('gpuPass' in report):
        raise ValueError('Need one queue diagnostic')
    key,mode,size=('gpuPass','profile-queue',13) if 'gpuPass' in report else ('queueTiming','queue-timing',7)
    g=report[key]
    if (g['mode']!=mode or not report['checks']['ok'] or any(len(r)!=size for r in g['trace']) or
            g['samples']!=len(g['trace']) or g['attempts']!=g['samples'] or g['invalid']):
        raise ValueError('Need complete native queue run')
    variant=report['variant']
    depth=next((d for name,d in (('two',2),('three',3))
                if variant.startswith('diagnostic-lod-benchmark-1-bundle-original-'+name+'-')),None)
    peak=report['packed']['timing']['peak']
    if depth is None or type(peak) is not int or not 0<peak<=depth:
        raise ValueError('Wrong queue depth')
    return g['trace'], depth, peak


if __name__=='__main__':
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument('log',type=Path)
    parser.add_argument('--ppm',type=float,default=200)
    parser.add_argument('--precision-ms',type=float,default=.2)
    args=parser.parse_args()
    rows,depth,peak=read(args.log.read_text())
    result=analyze(rows,args.ppm,args.precision_ms,depth)
    print(json.dumps(dict(peak=peak,**result),indent=2))
