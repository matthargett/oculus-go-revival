#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""Correlate Linux uinput writes with verified launcher frame IDs."""
import argparse,pathlib,re
from analyze import read,records,report

def injected(log,timeline):
    pattern=r'PRISM_UINPUT (\d+) (\d+) (\d+) (\d+) (\d+)'
    sent=[tuple(map(int,x)) for x in re.findall(pattern,timeline)]
    if len(sent)!=24:raise ValueError('Expected the complete set of 24 Linux input taps')
    seen=set()
    for r in records(log,timeline):
        if r['vendor']!=0xffff or r['product']!=0x2701 or r['status']!='producer':
            raise ValueError('Unverified device or missing exact producer ID')
        hit=[(i,bef,aft) for i,k,bef,aft,ok in sent
             if ok and r['key'] in {106:(22,19),105:(21,20)}[k]
             and r['event']<=aft and r['event']+1_000_000>bef]
        if len(hit)!=1 or hit[0][0] in seen:raise ValueError('Ambiguous input')
        seen.add(hit[0][0])
        yield dict(r,event=hit[0][1])
    if len(seen)!=len(sent):raise ValueError('Unmatched Linux input')

if __name__=='__main__':
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument('run',type=pathlib.Path)
    args=parser.parse_args()
    rows=list(injected(read(args.run/'home.log'),read(args.run/'timeline-home')))
    print('Event here refers to CLOCK_MONOTONIC immediately before write(2)')
    report(rows)
