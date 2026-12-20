#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""Join Pacific monotonic page-fault samples to 72 Hz SurfaceFlinger traces."""
import argparse
from bisect import bisect_left
import json
from pathlib import Path
import re
from pmu_report import records, report

# Actual presentations on the Go had 13.9038 ms spacing in nominal 72 Hz mode.
PERIOD = 13_903_800
WINDOWS = ((3_000_000,0), (PERIOD,0), (2*PERIOD,PERIOD), (3*PERIOD,2*PERIOD))
CLIENTS = ('vulkan','gles','dawn')


def presentations(text, app):
    layers = re.findall(r'^LAYER=(.*)$', text, re.M)
    if len(layers) != 1 or not re.fullmatch(
            rf'org\.gorevival\.xr14\.{app}/org\.gorevival\.xr14\.PrismSurface#\d+',
            layers[0]):
        raise ValueError('missing or wrong Prism layer')
    windows = re.findall(r'^SF_BEGIN\n(.*?)^SF_END$', text, re.S | re.M)
    if not windows or len(windows) != text.count('SF_BEGIN') or len(windows) != text.count('SF_END'):
        raise ValueError('incomplete SurfaceFlinger trace')
    times, previous = {}, set()
    for window in windows:
        current = set()
        period, *rows = window.splitlines()
        if not period.isdigit() or abs(int(period)-PERIOD)>100_000:
            raise ValueError('unexpected refresh mode')
        for line in rows:
            if not re.fullmatch(r'\d+[ \t]+\d+[ \t]+\d+[ \t]*', line):
                continue
            d,p,r = map(int,line.split())
            if not (0<d<=p<2**62 and 0<r<2**62):
                continue
            if d in times and times[d] != (p,r):
                raise ValueError('changed frame timestamp')
            times[d] = (p,r)
            current.add(d)
        if not current or (previous and not current.intersection(previous)):
            raise ValueError('empty or discontinuous surface samples')
        previous = current
    shown = [times[d][0] for d in sorted(times)]
    if len(shown)<2 or any(a>=b for a,b in zip(shown,shown[1:])):
        raise ValueError('insufficient or reordered presentations')
    return shown


def refreshes(shown, start, end):
    if not shown or shown[0] > start or shown[-1] < end:
        raise ValueError('surface data does not cover the PMU sample')
    slots = []
    for a,b in zip(shown,shown[1:]):
        if b<=start or a>=end:
            continue
        n = round((b-a)/PERIOD)
        if not 1<=n<=10:
            raise ValueError('invalid presentation spacing')
        # Only the last refresh in each gap is an observed presentation.
        for step in range(1,n+1):
            ns = a+round((b-a)*step/n)
            if start+3*PERIOD<=ns<end:
                slots.append((ns, step<n))
    if not slots:
        raise ValueError('no refreshes in common')
    return slots


def summary(result, shown):
    if 'faults' not in result:
        raise ValueError('missing PMU fault streams')
    if any(k.startswith('fault_') or k in ('partial_sf','partial_hwc','partial_'+result['app']) for k in result['warnings']):
        raise ValueError('incomplete PMU fault coverage')
    if set(result['targets']) != {result['app'], 'sf', 'hwc'}:
        raise ValueError('missing target')
    slots = refreshes(shown,result['timing']['first_ns'],result['timing']['last_ns'])
    targets = {t['pid']:name for name,t in result['targets'].items()}
    faults = {'all':[],**{name:[] for name in targets.values()}}
    for f in result['faults']:
        faults[targets[f['pid']]].append(f['ns'])
        faults['all'].append(f['ns'])
    hits = []
    for name, timestamps in faults.items():
        for left,right in WINDOWS:
            counts = [0,0]
            for ns, missed in slots:
                if bisect_left(timestamps,ns-right)>bisect_left(timestamps,ns-left):
                    counts[int(missed)] += 1
            hits.append(dict(target=name, earlier_ns=left, later_ns=right,
                             shown_with=counts[0], missed_with=counts[1]))
    missed = sum(int(flag) for _,flag in slots)
    return dict(shown=len(slots)-missed,missed=missed,windows=hits)


if __name__ == '__main__':
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument('counters',type=Path,nargs='+')
    parser.add_argument('--json',action='store_true')
    args=parser.parse_args()
    out=[]
    for path in args.counters:
        for lines in records(path.read_text()):
            app=lines['begin'][0]['app']
            if app not in CLIENTS:
                continue
            result=report(lines)
            row=dict(source=str(path), app=app)
            try:
                if result.get('missing'):
                    raise ValueError('client was absent')
                text=(path.parent/('timeline-'+app)).read_text(errors='replace')
                row.update(summary(result,presentations(text,app)))
            except (ValueError, FileNotFoundError) as err:
                row['warning']=str(err)
            out.append(row)
            if args.json:
                continue
            if 'warning' in row:
                print(path,app,'unavailable',row['warning'])
            else:
                w=row['windows'][0]
                print(path,app,'fault in prior 3 ms',
                      f"missed={w['missed_with']}/{row['missed']}",
                      f"shown={w['shown_with']}/{row['shown']}")
    if not out:
        raise SystemExit('no matched Prism client records')
    if args.json:
        print(json.dumps(out,indent=2))
