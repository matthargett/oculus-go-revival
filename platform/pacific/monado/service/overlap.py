#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Check whether an observer's timestamp could overlap a display interval."""
import argparse
from bisect import bisect_left
from decimal import Decimal
from collections import Counter
import json
from pathlib import Path
import re

from audit import feedback
from deadline import target
from stages import classify
from timing import SCAN, read_log


def parse_times(text, precise=False):
    intervals = []
    if precise:
        for line in text.splitlines():
            stamp, first, end = line.split()
            intervals.append((int(first), int(end)))
    else:
        for stamp in (re.findall(r'(?m)^SURFACE (\d+\.\d+) ', text) or re.findall(r'(?m)^(\d+\.\d+) ', text)):
            t = int(Decimal(stamp)*10**9)
            intervals.append((t,t+10**(9-len(stamp.split('.')[1]))))
    if not intervals or any(a>b for a,b in intervals) or any(a[1]>b[0] for a,b in zip(intervals, intervals[1:])):
        raise ValueError('expected ordered, non-overlapping stamps from one stream')
    return [(a,b) for a,b in intervals]


def overlaps(intervals, edge):
    i = bisect_left(intervals, (edge+SCAN,))-1
    return i >= 0 and intervals[i][1] > edge


def report(log, sf, observers):
    gr,_,_ = read_log(log)
    marks=re.findall(r'\bDirectAHB window=(\d+),(\d+)',log)
    if len(gr)!=1 or len(marks)!=1:
        raise ValueError('one active DirectAHB log required')
    lo,hi=map(int,marks[0])
    rows={w.system:w for w in gr[0][2] if w.ok and w.warp and w.source>0 and w.layers and lo<=w.pose<=hi}
    clocks,_=feedback(log)
    shown,drops,gaps=classify(rows,sf)
    delayed={i+1 for i,j,n in gaps}
    counts = {k:Counter() for k in ('ordinary','ready','late')}
    events=[]
    for i,w in rows.items():
        edge=target(clocks.get(w.desired),w.submit)
        if not edge:
            continue
        if i in delayed:
            acq=shown[i].ready if i in shown else w.acquire
            if not w.submit<=acq<2**62 or (w.status and i not in shown):
                continue
            kind='ready' if edge>=acq else 'late'
        elif (i in shown and i-1 in shown and not w.status and
              w.submit<=w.latch<=w.first<=shown[i].present and
              shown[i].present-shown[i-1].present < 1.5*SCAN):
            kind='ordinary'
        else:
            continue
        hits=[name for name, intervals in observers.items() if overlaps(intervals,edge)]
        c=counts[kind]
        c['total']+=1
        c['any']+=bool(hits)
        c.update(hits)
        if kind!='ordinary':
            events.append(dict(system=i,kind=kind,observers=hits))
    return dict(groups=counts, events=events)


if __name__=='__main__':
    p=argparse.ArgumentParser(description=__doc__)
    p.add_argument('log',type=Path)
    p.add_argument('sf',type=Path)
    p.add_argument('--poll',type=Path,action='append',default=[])
    p.add_argument('--precise',type=Path,action='append',default=[])
    args=p.parse_args()
    readings={f.name:parse_times(f.read_text(errors='replace'),f in args.precise)
              for f in [args.sf,*args.poll,*args.precise]}
    print(json.dumps(report(args.log.read_text(errors='replace'),args.sf.read_text(),readings),indent=2))
