#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""Prism Home controller timing. Android 14 lab-only debug builds.
All absolute times are MONOTONIC in ns except KeyEvent.getEventTime and
SystemClock.uptimeMillis in whole ms. Event-based deltas have <1ms
positive quantization bias for hardware events. No host clock or logcat
timestamps. A present fence isn't a physical panel or radio measurement.
"""
import argparse,csv,gzip,pathlib,re,sys
from math import ceil
from statistics import median

def read(p):
    if p.exists(): return p.read_text(errors='replace')
    return gzip.open(str(p)+'.gz','rt',errors='replace').read()

def latency(text):
    frames=set()
    if not re.search(r'^LAYER=SurfaceView.*xr14\.home.*BLAST',text,re.M):
        return frames
    for block in text.split('SF_BEGIN')[1:]:
        for line in block.split('SF_END')[0].splitlines():
            m=re.fullmatch(r'\s*(\d+)\s+(\d+)\s+(\d+)\s*',line)
            if not m:continue
            requested,present,ready=map(int,m.groups())
            if 0<ready<=present<2**63-1:frames.add((ready,present))
    return frames

def records(log,timeline=''):
    keys={};draws={};posts={}
    for tag,values in re.findall(r'\bINPUT_(KEY|DRAW|POST)\s+([-0-9 ]+)',log):
        seq,*data=map(int,values.split())
        dst={'KEY':keys,'DRAW':draws,'POST':posts}[tag]
        if seq in dst: raise ValueError('Repeated sequence ID in '+tag)
        dst[seq]=data
    frames=latency(timeline)
    for seq,data in sorted(keys.items()):
        key,device,source,vendor,product,tile,event_ms,dispatch,uptime_ms=data
        event=event_ms*1_000_000
        row=dict(seq=seq,key=key,device=device,source=hex(source),vendor=vendor,product=product,tile=tile,event=event,dispatch=dispatch)
        if not 0<=dispatch-event<500_000_000 or abs(dispatch//1000000-uptime_ms)>20:
            yield dict(row,status='clock/check');continue
        if seq not in draws:
            yield dict(row,status='undrawn');continue
        frame,visible,draw,raster,upload,done,width,height=draws[seq]
        row.update(frame=frame,draw=draw,raster=raster,upload=upload,done=done,width=width,height=height)
        if not (visible==tile and dispatch<=draw<=raster<=upload<=done):
            yield dict(row,status='inconsistent');continue
        fid,rc,requested,ready,latch,first,last,present=posts.get(seq,[0,-1,0,0,0,0,0,0])
        how='producer'
        if not(frame and frame==fid and rc==0 and draw<=ready<=present<2**63-1):
            cutoff=keys.get(seq+1,[0]*7+[draw+500_000_000])[7]
            eligible=[(r,p) for r,p in frames if done<=r<=p<cutoff]
            if len(eligible)!=1:
                yield dict(row,status='no-unique-present');continue
            ready,present=eligible[0];latch=0;how='BLAST-inferred'
        row.update(ready=ready,present=present,status=how)
        if draw<=latch<=present:row.update(latch=latch)
        yield row

def report(rows):
    print('events',len(rows),'statuses',{k:sum(r['status']==k for r in rows) for k in sorted(set(r['status'] for r in rows))})
    print('paths',sorted(set((r['device'],r['source'],r['vendor'],r['product']) for r in rows)))
    print('sizes',sorted(set((r['width'],r['height']) for r in rows if 'width' in r)))
    for status in ('producer','BLAST-inferred'):
        selected=[r for r in rows if r['status']==status]
        if not selected:continue
        print(status,'milliseconds  n  p50  p95  max')
        for a,b in [('event','dispatch'),('dispatch','draw'),('draw','raster'),('raster','upload'),('upload','done'),('done','ready'),('ready','latch'),('latch','present'),('ready','present'),('event','present')]:
            values=sorted((r[b]-r[a])/1e6 for r in selected if a in r and b in r)
            if values: print('%-18s %2d %6.2f %6.2f %6.2f'%(a+'->'+b,len(values),median(values),values[ceil(.95*len(values))-1],max(values)))
    return any('present' in row for row in rows)

if __name__=='__main__':
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument('run',type=pathlib.Path)
    parser.add_argument('--csv',type=pathlib.Path)
    args=parser.parse_args()
    data=list(records(read(args.run/'home.log'),read(args.run/'timeline-home')))
    if args.csv:
        with args.csv.open('w',newline='') as f:
            writer=csv.DictWriter(f,fieldnames=list(dict.fromkeys(k for r in data for k in r)))
            writer.writeheader();writer.writerows(data)
    if not report(data):sys.exit(1)
