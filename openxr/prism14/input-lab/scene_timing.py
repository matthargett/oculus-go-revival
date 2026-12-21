#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""Join the first stereo presentation of each marked pair to its application tap.
Only accepts exact XR_HISTORY source-pair matches with an in-frame publication.
Android native input events, CLOCK_MONOTONIC and frame history are in ns.
A displayed buffer's fence does not measure LCD light or controller radio time.
"""
from pathlib import Path
from collections import Counter,defaultdict
from statistics import median
from math import ceil
import re,gzip,csv,argparse

def read(p):
    if p.exists():return p.read_text(errors='replace')
    return gzip.open(str(p)+'.gz','rt',errors='replace').read()

def rows(log, timeline, window):
    by_pair=defaultdict(list)
    by_frame={}
    for fields in re.findall(r'\bXR_HISTORY row ([-\d ]+)',log):
        frame,pair,published,start,late,done,deadline,latency,rc,requested,ready,latch,first,last,composition,present,dequeue,release=map(int,fields.split())
        if frame in by_frame:raise ValueError('Repeated window frame. Split sessions before analysis.')
        by_frame[frame]=pair
        by_pair[pair].append((frame,published,late,done,rc,ready,latch,present))
    sent={}
    for fields in re.findall(r'\bPRISM_UINPUT (\d[\d ]+)',timeline):
        run,index,key,before,after,ok=map(int,fields.split())
        if run==window and ok: sent[index]=(key,before,after)
    sf=set()
    if re.search(r'^LAYER=org\.gorevival\.xr14\.vulkan/.*PrismSurface#',timeline,re.M):
        for block in timeline.split('SF_BEGIN')[1:]:
            for line in block.split('SF_END')[0].splitlines():
                m=re.fullmatch(r'\s*\d+\s+(\d+)\s+(\d+)\s*',line)
                if m:sf.add(tuple(map(int,m.groups())))
    seen=set()
    for fields in re.findall(r'\bXR_PAD ([-\d ]+)',log):
        serial,pair,key,device,source,drain,from_drain,event,dispatch,sample,end,predicted=map(int,fields.split())
        r=dict(serial=serial,pair=pair,key=key,device=device,source=hex(source),drain=drain,
               from_drain=from_drain,event=event,dispatch=dispatch,sample=sample,end=end,predicted=predicted)
        if serial in seen:raise ValueError('multiple session IDs or repeated keys')
        seen.add(serial)
        if sent:
            candidates=[(index,before,after) for index,(keycode,before,after) in sent.items()
                        if key in {105:(21,20),106:(22,19)}.get(keycode,()) and before<=event<=after]
            if len(candidates)!=1:
                yield dict(r,status='injection-unverified');continue
            r.update(zip(('injected_serial','before','after'),candidates[0]))
        if not 0<event<=dispatch<=sample<=end<event+1_000_000_000:
            yield dict(r,status='clock-order');continue
        history=sorted(by_pair[pair])
        if not history:
            yield dict(r,status='pair-unseen');continue
        # No nearest-frame fallback. A missing first present fence is censored,
        # never replaced by the timewarp of a different layer or later pair.
        frame,pub,late,done,rc,ready,latch,present=history[0]
        r.update(frame=frame,published=pub,late=late,done=done,ready=ready,latch=latch,present=present)
        if frame!=1 and not (frame-1 in by_frame and by_frame[frame-1]<pair):
            yield dict(r,status='source-transition-unknown');continue
        if not sample<=pub<=end:
            yield dict(r,status='publication-outside-API');continue
        if rc or not pub<=late<=done<=present<2**63-1 or not 0<ready<=present or not 0<latch<=present:
            yield dict(r,status='bad-first-fence');continue
        r['sf_confirmed']=int((present,ready) in sf)
        if 'SF_BEGIN' in timeline and not r['sf_confirmed']:
            yield dict(r,status='no-sf-corroboration');continue
        yield dict(r,status='matched')

def report(records):
    print('n',len(records),'states',dict(Counter(x['status'] for x in records)))
    for policy in [None,0,1]:
        subset=[r for r in records if r['status']=='matched' and (policy is None or r['drain']==policy)]
        if not subset: continue
        print('drain',policy,'hit',sum(r['from_drain'] for r in subset),'n',len(subset),'milliseconds p50 p95 max')
        for a,b in [('before','dispatch'),('event','dispatch'),('dispatch','sample'),('event','sample'),('sample','published'),('published','late'),('late','present'),('sample','present'),('event','present'),('before','present')]:
            data=sorted((r[b]-r[a])/1e6 for r in subset if a in r)
            if data: print('%-22s %6.2f %6.2f %6.2f'%(a+'->'+b,median(data),data[ceil(len(data)*.95)-1],max(data)))

if __name__=='__main__':
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument('run',type=Path)
    parser.add_argument('window',choices=('ref','boost'))
    parser.add_argument('--csv',type=Path)
    args=parser.parse_args()
    data=list(rows(read(args.run/(args.window+'.log')),read(args.run/('timeline-'+args.window)),int(args.window=='boost')))
    if args.csv:
        with args.csv.open('w',newline='') as f:
            w=csv.DictWriter(f,fieldnames=list(dict.fromkeys(k for r in data for k in r)))
            w.writeheader()
            w.writerows(data)
    report(data)
    if not any(x['status']=='matched' for x in data):raise SystemExit(1)
