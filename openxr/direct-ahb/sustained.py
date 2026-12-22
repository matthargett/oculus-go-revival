#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""Score a bounded two-minute run using actual displayed fences and thermal samples."""
import argparse
from collections import Counter
from decimal import Decimal
import json
from pathlib import Path
from statistics import median
from cadence import report, audit, clock_window, require


def records(text, first, last, max_gap):
    rows = []
    prev = -1
    for line in text.splitlines():
        fields = line.split()
        t = int(Decimal(fields[0]) * 10**9)
        require(t > prev, "non-monotonic samples")
        prev = t
        if first <= t <= last:
            rows.append((t, fields[1:]))
    require(rows, "missing samples")
    times = [first] + [t for t, _ in rows] + [last]
    require(max(b-a for a,b in zip(times,times[1:])) <= max_gap, "sampling gap")
    return rows


def sensors(heat, hints, first, last):
    require('early return' not in heat, "thermal abort")
    data = [dict(field.split('=', 1) for field in row)
            for _, row in records(heat, first, last, 6_000_000_000)]
    temp = [int(x['temp']) / 10 for x in data]
    require(min(temp) > 0, "missing TSENS")
    states = records(hints, first, last, 2_000_000_000)
    floors = {int(row[0]) for _, row in states}
    require(len(floors) == 1, "minimum power level changed")
    readings = [dict(field.split('=', 1) for field in row[1:]) for _, row in states]
    counts = {}
    for name in ('hints', 'rejected', 'expired', 'raised', 'kicks', 'errors', 'clears'):
        values = [int(x[name]) for x in readings]
        require(values == sorted(values), "counter reset")
        counts[name] = values[-1] - values[0]
    return dict(max_tsens_c=max(temp), median_tsens_c=round(median(temp), 2),
                samples=len(temp), online=dict(Counter(x['online'] for x in data)),
                min_pwrlevel=floors.pop(), counters=counts,
                requested_hz=dict(Counter(int(x['hz']) for x in readings)))


def score(log, sf, clock, heat, hints):
    out = report('vk', log, sf, clock)
    start, end = (out['client'][key] for key in ('start_ns', 'end_ns'))
    require(end-start >= 120_000_000_000, "short trial")
    require(out['clock']['max_gap_ms'] <= 2000, "clock capture gap")
    out['sensors'] = sensors(heat, hints, start, end)
    out['blocks'] = []
    for i in range(4):
        a = start + 30_000_000_000 * i
        b = a + 30_000_000_000 - 1
        block, = audit(log, sf, 0, a, b)
        require(block['span_s'] >= 28.5, "partial block")
        out['blocks'].append(dict(display=block, clock=clock_window(clock, a, b),
                                  sensors=sensors(heat, hints, a, b)))
    return out


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    names = ('log', 'sf', 'clock', 'heat', 'hints')
    for name in names:
        parser.add_argument(name, type=Path)
    args = parser.parse_args()
    print(json.dumps(score(*(getattr(args, key).read_text(errors='replace')
                             for key in names)), indent=2))
