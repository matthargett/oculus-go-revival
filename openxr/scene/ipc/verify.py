# SPDX-License-Identifier: GPL-3.0-only
"""Check a single Prism APK run collected in the isolated guest."""
import argparse
import re
from pathlib import Path


def verify(text, inner, check):
    def one(pattern):
        matches = re.findall(pattern, text)
        if len(matches) != 1:
            raise ValueError(f'Expected one {pattern}, got {len(matches)}')
        return matches[0]

    one('PrismColor swap=srgb writes=unorm')
    one('Vulkan 1.1 native multiview enabled mask=3')
    one('lighting=dual ssgi=6 volume=analytic')
    one(f'eye=1280x1440 source={inner}x{inner*9//8} ')
    center = float(one(fr'PrismConfig inner={inner} center=([.0-9]+) linear=0 check={int(check)}'))
    expected = 1.0 if inner == 1280 else min(.5,128.0/inner)
    if abs(center-expected) > .00051:
        raise ValueError('Check center setting')
    ipd = [float(one(fr'PrismView eye={i} xyz=([-0-9.]+),')) for i in range(2)]
    if ipd[0] >= ipd[1]:
        raise ValueError('Missing or reversed eye positions')
    count = int(one(r'Prism\s*:?\s*closed frames=(\d+)'))
    if 'Prism application stopped after failure' in text or 'Fatal signal' in text:
        raise ValueError('Aborted run')
    if check:
        if count != 30 or 'PrismWindow' in text:
            raise ValueError('Expected isolated 30-frame readback')
        rows = re.findall(r'PrismCheck frame=(\d+) row=(\d+) detail=(\d+),(\d+) distinct=(\d+) hash=(\d+),(\d+)', text)
        if [(a,b) for a,b,*_ in rows] != [('7','820'),('14','720'),('20','820')]:
            raise ValueError('Incomplete readbacks')
        if any(min(int(l),int(r))<=100 or int(d)<=8 for _,_,l,r,d,_,_ in rows):
            raise ValueError('Missing stereo detail')
        if any(rows[0][i]==rows[2][i] for i in (5,6)):
            raise ValueError('An eye did not advance')
        return dict(frames=count, distinct=[int(row[4]) for row in rows])
    start = int(one(r'PrismWindow start_ns=(\d+)'))
    end, intervals, duration, fps, longest = one(
        r'PrismWindow end_ns=(\d+) intervals=(\d+) ms=([.0-9]+) fps=([.0-9]+) max_ms=([.0-9]+)')
    ns = int(end)-start
    if ns < 10_000_000_000 or 'PrismCheck' in text or not 0 < int(intervals) < count:
        raise ValueError('Incomplete or instrumented timing window')
    if abs(float(duration)-ns/1e6)>.00051 or abs(float(fps)-1e9*int(intervals)/ns)>.00051:
        raise ValueError('Inconsistent timing')
    return dict(frames=count, seconds=ns/1e9, intervals=int(intervals),
                app_fps=float(fps), max_ms=float(longest))


if __name__ == '__main__':
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument('log', type=Path)
    parser.add_argument('--inner', type=int, default=1280)
    parser.add_argument('--check', action='store_true')
    args=parser.parse_args()
    print(verify(args.log.read_text(errors='replace'),args.inner,args.check))
