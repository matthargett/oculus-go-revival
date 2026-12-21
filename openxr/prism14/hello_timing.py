# SPDX-License-Identifier: GPL-3.0-only
"""Measure hello_xr source changes, actual layer presentations and tracked gyro age."""
import argparse
import json
from pathlib import Path
import re

from history import distribution, join, SCAN
from packet import decode, read


def summarize(rows, stamps):
    if len(rows)<2:
        raise ValueError('need two or more presentations')
    dt = (rows[-1][0]-rows[0][0])*1e-9
    sources = len(set(f.pair for p,d,f in rows))
    missed = sum(max(0, round((b[0]-a[0])/SCAN)-1) for a,b in zip(rows,rows[1:]))
    gyro = []
    for p,d,f in rows:
        if f.id not in stamps:
            raise ValueError('missing packet for displayed post')
        sample,g = stamps[f.id]
        if sample!=f.sample or not 0<f.begin<=sample<=f.swap or not sample<=f.ready<=p:
            raise ValueError('unmatched pose or clock order')
        if g:
            gyro.append(p-g)
    return dict(shown=len(rows), span_s=round(dt,4), missing_physical_slots=missed,
                sources=sources, present_hz=round((len(rows)-1)/dt,3),
                source_hz=round((sources-1)/dt,3), tracked=len(gyro),
                held=len(rows)-len(gyro), gyro_to_present_ms=distribution(gyro),
                sample_to_present_ms=distribution(p-f.sample for p,d,f in rows))


def analyze(log,text,pkg):
    component = pkg+'/android.app.NativeActivity'
    if 'Status: ok' not in text or not re.search(r'mCurrentFocus=.* '+re.escape(component)+r'\}',text):
        raise ValueError('no focus')
    broker = 'OpenXR-Loader Got runtime: package: org.gorevival.openxr,' in log
    manifest = ('RuntimeInterface::LoadRuntime succeeded loading runtime defined in manifest file '
                '/odm/etc/openxr/1/active_runtime.aarch64.json using interface version 1 ' in log)
    if (broker==manifest or 'PacificXR Loader negotiation result 0' not in log or
            'PacificXR NativeActivity surface path=runtime child' not in log):
        raise ValueError('missing runtime or child')
    history, rows = join(log,text,activity=component)
    stamps = decode(log)
    return dict(package=pkg, discovery='broker' if broker else 'odm', guard_skips=log.count('PacificXR XR_GUARD '),
                exact_present=history['confirmed'], all=summarize(rows,stamps),
                after_first_second=summarize([r for r in rows if r[0]>=rows[0][0]+10**9],stamps))


def launches(body, marker):
    matches = list(re.finditer(marker,body,re.M))
    return [(m[1],body[m.start():following.start() if following else len(body)])
            for m,following in zip(matches,matches[1:]+[None])]


def report(log,text):
    pkg = r'(org\.khronos\.openxr\.hello_xr\.(?:vulkan|opengles))'
    procs = launches(log, r'^ActivityManager Start proc \d+:'+pkg+'/')
    tests = launches(text, r'^TEST '+pkg+'$')
    if not tests or [p for p,t in procs]!=[p for p,t in tests]:
        raise ValueError('expected a matching process for each launch')
    return [analyze(l,t,p) for (p,l),(_,t) in zip(procs,tests)]


if __name__=='__main__':
    cli = argparse.ArgumentParser(description=__doc__)
    cli.add_argument('log', type=Path)
    cli.add_argument('timeline', type=Path)
    args = cli.parse_args()
    print(json.dumps(report(read(args.log), read(args.timeline)), indent=2))
