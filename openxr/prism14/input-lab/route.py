#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""Compare a native queue round trip to immediate owned D-pad processing."""
from argparse import ArgumentParser
from collections import Counter
from pathlib import Path
from math import ceil
from statistics import median
from scene_timing import rows,read
import csv,re

def last_launch(log):
    """Drop an unmarked history tail left by the stopped process."""
    start=list(re.finditer(r'^Prism eye=\d+x\d+ ',log,re.M))
    if len(start)!=1:
        raise ValueError('expected exactly one Prism launch')
    pos=start[0].start()
    if re.search(r'\b(?:XR_PAD|XR_INPUT_PATH)\b',log[:pos]):
        raise ValueError('refusing to discard earlier inputs')
    return log[pos:]

def routed(log,timeline,window):
    trace={}
    for data in re.findall(r'\bXR_INPUT_PATH ([-\d ]+)',log):
        seq,*values=map(int,data.split())
        if seq in trace:raise ValueError('Repeated dispatch ID')
        trace[seq]=values
    for r in rows(log,timeline,window):
        seq=r['serial']
        if seq not in trace:
            yield dict(r,status='unmarked');continue
        mode,handled,first_late,first_event,first,located,returned,acquired=trace[seq]
        r.update(mode=mode,direct=handled,first_late=first_late,first=first,
                 located=located,returned=returned,acquired=acquired)
        if mode!=handled or first_event!=r['event'] or not r['event']<=first<=r['dispatch']<=r['sample']:
            r['status']='dispatch-order'
        if not located<=returned<=acquired<=r['sample']:
            r['status']='pose-order'
        yield r

def full_window(data):
    # The Linux RAM lab sends exactly 24 alternating four-key blocks.
    return len(data)==96 and all(
        r['status']=='matched' and r.get('sf_confirmed')==1 and
        r.get('injected_serial')==r['serial']==n and
        r['mode']==r['direct']==((n-1)//4)%2
        for n,r in enumerate(data,1))

def report(data):
    print('status',Counter(r['status'] for r in data))
    for mode in (0,1):
        group=[r for r in data if r['status']=='matched' and r['mode']==mode]
        if not group:continue
        print('direct',mode,'n',len(group),'first at late poll',sum(r['first_late'] for r in group),'dispatch at late poll',sum(r['from_drain'] for r in group))
        print('milliseconds              median     p95      max')
        for a,b in [('event','first'),('first','dispatch'),('event','dispatch'),('dispatch','sample'),
                    ('event','sample'),('located','returned'),('returned','acquired'),('located','sample'),
                    ('sample','published'),('published','late'),('late','present'),
                    ('sample','present'),('event','present'),('before','present')]:
            x=sorted((r[b]-r[a])/1e6 for r in group if a in r)
            if x:print('%-25s %7.3f %7.3f %7.3f'%(a+'->'+b,median(x),x[ceil(.95*len(x))-1],max(x)))

if __name__=='__main__':
    p=ArgumentParser(description=__doc__)
    p.add_argument('run',type=Path)
    p.add_argument('window',choices=('ref','boost'))
    p.add_argument('--csv',type=Path)
    p.add_argument('--last-launch',action='store_true',
                   help='discard an input-free log tail before a single launch marker')
    p.add_argument('--require-window',action='store_true',
                   help='require all 96 Linux taps, policies and matching display fences')
    a=p.parse_args()
    log=read(a.run/(a.window+'.log'))
    if a.last_launch:log=last_launch(log)
    data=list(routed(log,read(a.run/('timeline-'+a.window)),int(a.window=='boost')))
    report(data)
    if a.csv:
        with a.csv.open('w',newline='') as f:
            out=csv.DictWriter(f,fieldnames=list(dict.fromkeys(k for r in data for k in r)))
            out.writeheader();out.writerows(data)
    if not data or any(r['status']!='matched' for r in data):raise SystemExit(1)
    if a.require_window and not full_window(data):raise SystemExit('incomplete Linux input window')
