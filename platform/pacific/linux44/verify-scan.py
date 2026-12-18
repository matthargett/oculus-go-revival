#!/usr/bin/env python3
"""Validate a private 4.4 console-ramoops without printing device identifiers."""
import argparse
from pathlib import Path
import re

from check import require


def verify_pulses(text):
    trace = re.findall(r'pacific-pulse: link=(\d+) rows=(\d+) level=(\d+) max=(\d+) '
                       r'start=(\d+) width=(\d+) tx=(-?\d+)|pacific-lab: vsync requested=(\d+)', text)
    expected = [(5019, 0), (5019, 1606), 60, (4183, 1606), 72, (4183, 0)]
    steps = []
    for event in trace:
        if event[-1]:
            steps.append(int(event[-1]))
            continue
        link, rows, level, maximum, start, width, tx = map(int, event[:-1])
        require(link == 0 and maximum == 4095 and tx == 16, 'incomplete left-link DCS transfer')
        high = rows*level//(maximum*10)
        require((start, width) == ((rows-high)//8, high//4), 'incorrect strobe register values')
        steps.append((rows, level))
    require(steps == expected, 'missing or misplaced BOE pulse change')
    print('Left DSI pulse programming verified at both rates and shutdown')


def verify(text, mesh=False, trace=False):
    require(text.count('pacific-lab: started 4.4.302-pacific') == 1, 'wrong or mixed boot')
    require('pacific-lab: return to Android' in text, 'no normal return')
    require('pacific-lab: fb 1440x2560 virt=1440x5120' in text, 'wrong geometry')
    if mesh:
        require(text.count("pacific-lab: optics v6-rgb centers=608/1952") == 1, "missing RGB mesh")
    if trace:
        verify_pulses(text)
    for hz in (60, 72):
        captures = re.findall(
            rf'pacific-lab: pattern hz={hz} quadrant=(\d) page=([01]) DSI=([0-9a-f]{{8}})/([0-9a-f]{{8}})', text)
        require([int(q) for q, *_ in captures] == [0, 1, 2, 3, 4, 0], 'incomplete pattern sequence')
        require(all(a[1] != b[1] for a, b in zip(captures, captures[1:])), 'no page flip')
        pairs = [(int(a,16),int(b,16)) for _,_,a,b in captures]
        require(all(a and b for a,b in pairs), 'missing DSI signature')
        require(pairs[0] == pairs[-1], 'base frame not restored')
        for link in range(2):
            indices = [1+2*link, 2+2*link]
            require(len({pairs[i][link] for i in [0]+indices}) == 3, 'missing eye response')
            require(all(pairs[i][1-link] == pairs[0][1-link] for i in indices),
                    'unexpected change on other link')
        times = re.findall(rf'pacific-lab: vsync requested={hz} attribute={hz} n=(\d+) mHz=(\d+) '
                           r'range_us=(\d+)\.\.(\d+) outside5pct=(\d+) duty=(\d+) backlight=(\d+)', text)
        require(len(times)==1, 'missing cadence record')
        n,rate,lo,hi,bad,duty,light = map(int,times[0])
        require(n==90 and abs(rate-1000*hz)<500 and not bad, 'unstable rate')
        require(950000 <= lo*hz <= hi*hz <= 1050000, 'invalid interval range')
        require(duty==10 and light==100, 'unexpected backlight state')
        print(f'{hz} Hz: both eyes on both links, {n} intervals, {rate/1000:.3f} Hz, {lo}–{hi} us')
    require(not re.search('Kernel panic|pacific-lab: worker (?!exit 0)|[Uu]nderrun', text),
            'worker or panel errors')
    require('failed to call cmd_dma_tx' not in text, 'DSI command failure, check strobe programming')


if __name__ == '__main__':
    cli = argparse.ArgumentParser(description=__doc__)
    cli.add_argument('console',type=Path)
    cli.add_argument('--mesh', action='store_true', help='require the v6 calibrated target')
    cli.add_argument('--trace', action='store_true', help='verify BOE trace-pulse.patch output')
    args=cli.parse_args()
    verify(args.console.read_text(errors='replace'), args.mesh, args.trace)
