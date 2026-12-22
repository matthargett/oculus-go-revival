# SPDX-License-Identifier: GPL-3.0-only
"""Collapse overlapping dumpsys SurfaceFlinger --latency samples from one layer."""
import argparse
import json
import math
from pathlib import Path
import re
from statistics import median

def summary(text):
    layers=set(re.findall(r'^org\.gorevival\.xr14\..*PrismSurface#\d+',text,re.M))
    if len(layers)!=1:
        raise ValueError('need one focused Prism Surface')
    windows=re.findall(r'^SF_BEGIN\n(.*?)^SF_END$',text,re.S|re.M) or [text]
    if len(windows) != (text.count('SF_BEGIN') or 1):
        raise ValueError('partial trace')
    by_desired={}
    last=set()
    for window in windows:
        rows={}
        for line in window.splitlines():
            match=re.fullmatch(r'(\d+)[ \t]+(\d+)[ \t]+(\d+)[ \t]*',line)
            if not match:continue
            d,p,r=map(int,match.groups())
            if not 0<d<=p<2**62 or not 0<r<2**62:continue
            if d in by_desired and by_desired[d]!=(p,r):
                raise ValueError('changed presentation time')
            rows[d]=(p,r)
        if not rows or (last and not last.intersection(rows)):
            raise ValueError('no overlapping samples from this layer')
        last=set(rows)
        by_desired.update(rows)
    rows=sorted((d,p,r) for d,(p,r) in by_desired.items())
    deltas=[b[1]-a[1] for a,b in zip(rows,rows[1:])]
    if not deltas or min(deltas)<=0:raise ValueError('insufficient or reordered timestamps')
    n=len(deltas)
    missed=sum(max(0,round(v/13888889)-1) for v in deltas)
    def ms(a):
        return [round(x/1e6,3) for x in (median(a),sorted(a)[math.ceil(.95*len(a))-1],max(a))]
    return dict(samples=len(windows),intervals=n,seconds=round(sum(deltas)*1e-9,4),
        actual_hz=round(n*1e9/sum(deltas),4), missed=missed,
        coverage_pct=round(n*100/(n+missed),3),interval_ms=ms(deltas),
        desired_to_present_ms=ms([p-d for d,p,r in rows]),
        ready_to_present_ms=ms([p-r for d,p,r in rows]),
        desired_to_ready_ms=ms([r-d for d,p,r in rows]))

if __name__=='__main__':
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument('timeline',type=Path,nargs='+')
    for path in parser.parse_args().timeline:
        print(path,json.dumps(summary(path.read_text())))
