#!/usr/bin/env python3
# SPDX-License-Identifier: BSD-3-Clause
"""Partition a traced XR cycle by the renderer callback and KGSL coverage."""
import argparse
from collections import defaultdict
import json
from pathlib import Path

from dawn_queue import distribution
from dawn_submit import gpu_thread, kgsl, wire_calls
from fence_report import report
from flow import cycle_points, WALL

STAGES = (*WALL[:3], 'send_to_callback', 'callback', 'callback_to_token', *WALL[4:])


def partition(events, active, wire):
    candidates, accepted = cycle_points(events)
    raf = [e for e in events if e['name'] == 'ExecuteRAFCallbacks' and 'dur' in e]
    if len({(e['pid'], e['tid']) for e in raf}) != 1:
        raise ValueError('Need one renderer')
    wall, gap = defaultdict(list), defaultdict(list)
    overlap, rows = [], []

    def measure(a, b):
        # active is the union of KGSL submit through retire across all contexts.
        occupied = sum(max(0, min(b, y)-max(a, x)) for x, y in active)
        return (b-a-occupied)/1000

    for points in accepted:
        cb = [e for e in raf if points[3] <= e['ts'] <= e['ts']+e['dur'] <= points[4]]
        if len(cb) != 1:
            continue
        a = cb[0]['ts']
        points = points[:4]+[a, a+cb[0]['dur']]+points[4:]
        row = dict(start_us=points[0], stop_us=points[-1])
        for name, x, y in zip(STAGES, points, points[1:]):
            wall[name].append((y-x)/1000)
            row[name] = measure(x, y)
            gap[name].append(row[name])
        gap['cycle'].append(measure(points[0], points[-1]))
        wall['cycle'].append((points[-1]-points[0])/1000)
        rows.append(row)
        # A second, overlapping attribution for the unsplit renderer.
        draws = [(e, jobs) for e, jobs in wire if len(jobs) == 2 and
                 points[0] <= e['ts'] <= e['ts']+e['dur'] <= points[-1]]
        if len(draws) == 1:
            e, jobs = draws[0]
            overlap.append(measure(e['ts'], jobs[1]['queued']))
    if not rows:
        raise ValueError('No complete XR cycle with exactly one renderer callback')
    return dict(candidates=candidates, complete=len(rows),
                wall_ms={k: distribution(v) for k, v in wall.items()},
                uncovered_ms={k: distribution(v) for k, v in gap.items()},
                uncovered_wire_to_second_queue_ms=distribution(overlap) if overlap else None,
                largest_gap_cycle_ms=rows[gap['cycle'].index(max(gap['cycle']))])


def analyze(events, lines, trim=0):
    lo, hi = report(events, lines)['window_us']
    lo += round(1000*trim)
    if trim < 0 or lo >= hi:
        raise ValueError('Invalid trim')
    tid = gpu_thread(events)
    active, work = kgsl(lines, (lo, hi), tid)
    wire = list(wire_calls(events, work, (lo, hi), tid))
    window = [e for e in events if lo <= e.get('ts', -1) < hi]
    return partition(window, active, wire)


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('chrome', type=Path)
    parser.add_argument('kernel', type=Path)
    parser.add_argument('--trim-ms', type=float, default=0)
    args = parser.parse_args()
    events = [json.loads(line) for line in args.chrome.read_text().splitlines()]
    lines = args.kernel.read_text().splitlines()
    print(json.dumps(analyze(events, lines, args.trim_ms), indent=2))
