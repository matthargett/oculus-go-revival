#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Measure DirectAHB producer stalls and queue order against Monado."""
import argparse
from bisect import bisect_left, bisect_right
from collections import namedtuple
import json
from pathlib import Path
import re

from client import parse_calls
from deadline import ms
from flight import jobs, report as flight
from timing import app_events


Wait = namedtuple('Wait','display period before resume after submitted')


def inside(series, lo, hi):
    times, rows = series
    return rows[bisect_left(times,lo):bisect_right(times,hi)]


def schedule(log, series, warps, bad, lo, hi, allow_partial):
    values = re.findall(r'DirectAHB guard considered=(\d+) deferred=(\d+) errors=(\d+)',log)
    intervals = re.findall(r'DirectAHB window=\d+,\d+ intervals=(\d+)',log)
    if len(values)!=1 or len(intervals)!=1:
        raise ValueError('expected one guarded window')
    considered, deferred, errors = map(int, values[0])
    if not considered or considered!=int(intervals[0]) or errors or deferred>considered:
        raise ValueError('incomplete clock or sleep support')
    waits=[]
    for row in re.findall(r'DirectAHB deferred=(\S+)',log):
        w=Wait(*map(int,row.split(',')))
        if not (lo<=w.before<w.resume<=w.after<=w.submitted<=hi and
                13600000<=w.period<=14200000 and 6000000<=w.display-w.before<=8100000 and
                w.display-w.resume==5800000 and (not waits or waits[-1].submitted<w.before)):
            raise ValueError('bad guard timestamps')
        waits.append(w)
    missing=deferred-len(waits)
    if missing<0 or (missing and (not allow_partial or not waits)):
        raise ValueError('missing or surplus defer record')
    crossed=dispatched=asleep=0
    still_late=[]
    matched=set()
    for w in waits:
        # Only the wait's own producer submit may identify the batch.
        batches=inside(series,w.after-1000,w.submitted+1000)
        if len(batches)!=1:
            raise ValueError('ambiguous producer submission')
        client=batches[0]
        if client in matched:
            raise ValueError('duplicate producer submission')
        matched.add(client)
        # A strict gap avoids counting microsecond trace quantization.
        ahead=inside(warps,w.before+1000,client.queued-1000)
        crossed+=bool(ahead)
        asleep+=any(batch.queued<w.after-1000 for batch in ahead)
        dispatched+=any(batch.submitted<client.submitted for batch in ahead)
        if client in bad:
            still_late.append(bad[client])
    return dict(considered=considered,deferred=deferred,errors=errors,
                retained=len(waits),missing=missing,
                queued_bounds=[crossed,crossed+missing],
                submitted_first_bounds=[dispatched,dispatched+missing],
                warp_queued_before_client=crossed,queued_by_sleep_return=asleep,
                warp_submitted_first=dispatched,remaining_collisions=still_late,
                requested_ms=ms(w.resume-w.before for w in waits),
                elapsed_ms=ms(w.after-w.before for w in waits),
                overshoot_ms=ms(w.after-w.resume for w in waits),
                total_elapsed_ms=round(sum(w.after-w.before for w in waits)/1e6,3))


def report(log,sf,pulse,guarded=False,allow_partial=False):
    info=flight(log,sf,pulse)
    if info['uncovered_first']:
        raise ValueError('unmatched first delay')
    lo,hi=map(int,re.search(r'DirectAHB window=(\d+),(\d+)',log).groups())
    records,_=jobs(pulse)

    def index(ids):
        rows=[x for x in records if x.tid in ids]
        return [x.queued for x in rows],rows

    client=index(info['producers'])
    warps=index([info['issuer']])
    collided={}
    for event in info['events']:
        if event['bucket']!='submit_acquire_minus_gpu':
            continue
        for batch in event['batch']['producer_batches']:
            key=batch['context'],batch['sequence'],batch['priority']
            hits=[x for x in client[1] if (x.ctx,x.seq,x.prio)==key]
            if len(hits)!=1:
                raise ValueError('ambiguous producer key')
            collided[hits[0]]=event['system']

    streams,_=parse_calls(log)
    groups=dict(collided=[],other=[])
    excluded=0
    for calls in streams.values():
        for a,b in zip(calls,calls[1:]):
            if a.api!='I' or b.api!='R' or not lo<=a.end<=hi:
                continue
            found=inside(client,a.end,b.start)
            if len(found)!=1:
                excluded+=1
                continue
            x=found[0]
            cpu=b.cpu_start-a.cpu_end
            if cpu<0:
                raise ValueError('nonmonotonic producer CPU clock')
            groups['collided' if x in collided else 'other'].append((x,b.start-a.end,cpu,b.start))

    def summary(items):
        bounded=[max(0,x.submitted-x.queued-cpu) for x,_,cpu,stop in items if x.submitted<=stop]
        return dict(count=len(items),wall_ms=ms(w for _,w,_,_ in items),cpu_ms=ms(c for _,_,c,_ in items),
                    wall_minus_cpu_ms=ms(w-c for _,w,c,_ in items),
                    dispatch_ms=ms(x.submitted-x.queued for x,_,_,_ in items),
                    first_inflight=sum(x.inflight==1 for x,_,_,_ in items),
                    submitted_by_release=len(bounded),other_than_issuing_thread_ms=ms(bounded),
                    over_1ms_outside_issuer=sum(x>1000000 for x in bounded))

    out=dict(collision_batches=len(collided),excluded_calls=excluded,
             cohorts={k:summary(items) for k,items in groups.items()})
    predicted=[]
    for a in app_events(log)[0]:
        if lo<=a.begin<=hi:
            hits=inside(client,a.begin,a.delivered)
            if len(hits)==1:
                predicted.append((a.display,hits[0]))
    if len(set(x for t,x in predicted))!=len(predicted):
        raise ValueError('nonunique producer prediction')
    out['predictions']=len(predicted)
    out['collisions']=[dict(system=collided[x],display_lead_ns=t-x.queued,
                            producer_dispatch_ns=x.submitted-x.queued,
                            before_tick_pair_ns=x.local_ns-x.queued,
                            after_tick_pair_ns=x.submitted-x.local_ns)
                       for t,x in predicted if x in collided]
    if guarded:
        out['guard']=schedule(log,client,warps,collided,lo,hi,allow_partial)
    else:
        if 'DirectAHB guard ' in log:
            raise ValueError('use --guarded for measured deferrals')
        # The untreated run has no decision stamp. Use KGSL entry and
        # vary the assumed time from the decision to the kernel event.
        out['sensitivity']=[]
        for offset in (0,50000,100000,200000):
            hits=[(t,x) for t,x in predicted if 6000000<=t-x.queued+offset<=8100000]
            out['sensitivity'].append(dict(assumed_ns=offset,candidates=len(hits),
                    collisions=sum(x in collided for t,x in hits),
                    requested_ms=ms(t-5800000-x.queued+offset for t,x in hits)))
    return out


if __name__=='__main__':
    p=argparse.ArgumentParser(description=__doc__)
    p.add_argument('log',type=Path)
    p.add_argument('sf',type=Path)
    p.add_argument('pulse',type=Path)
    p.add_argument('--guarded',action='store_true')
    p.add_argument('--allow-partial',action='store_true',
                   help='report missing hold logs and bound queue ordering, preserving all other checks')
    args=p.parse_args()
    print(json.dumps(report(args.log.read_text(errors='replace'),args.sf.read_text(),
                            args.pulse.read_text(errors='replace'),args.guarded,args.allow_partial),indent=2))
