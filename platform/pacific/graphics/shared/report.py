#!/usr/bin/env python3
# SPDX-License-Identifier: Apache-2.0
"""Summarize the live shared-image test separately from Android's layer history."""
import argparse
from itertools import groupby
import json
from pathlib import Path
import re
from statistics import median


def probe(log):
    lines = []
    for line in log.splitlines():
        m = re.search(r'(?:^|\s)GoShared\s*:?\s+(.+)', line.rstrip())
        if m:
            lines.append(m[1])
    if not lines or lines[-1] != 'end':
        raise ValueError('incomplete shared-image launch')
    failure = next((s for s in lines if s.startswith(('failure', 'unavailable'))), None)
    if failure:
        raise ValueError(failure)

    def one(pattern):
        matches = [re.fullmatch(pattern, s) for s in lines]
        match, = [m for m in matches if m is not None]
        return match.groups()

    mode, = one('start mode=(continuous|demand)')
    w, h, usage = map(int, one(r'width=(\d+) height=(\d+) usage=(\d+)'))
    count, copy = map(int, one(r'count=(\d+) readback=([01])'))
    if count != 1 or lines.count('acquired') != 1:
        raise ValueError('expected one shared image and acquire')
    for n in (24, 48, 72):
        presented, matches = map(int, one(fr'frames={n} presents=(\d+) matches=(\d+)'))
        if presented != (1 if mode == 'continuous' else n):
            raise ValueError('wrong number of presentation requests')
        if not 0 <= matches <= n * copy:
            raise ValueError('invalid readback count')
    total, p50, p95, peak = map(int, one(r'done ns=(\d+) submitFenceNs p50=(\d+) p95=(\d+) max=(\d+)'))
    if not 0 < p50 <= p95 <= peak <= total:
        raise ValueError('invalid submission timing')
    return dict(mode=mode, extent=[w, h], sharedUsage=usage, images=count, updates=n,
                presentCalls=presented, readbackMatches=matches if copy else None,
                elapsedNs=total, submitToFenceNs=dict(median=p50, p95=p95, maximum=peak))


def layer(timeline):
    """Combine overlapping ring-buffer samples only for the same BLAST SurfaceView."""
    regex = r'^LAYER=([^\n]+)\nSF_BEGIN\n(.*?)^SF_END$'
    dumps = re.findall(regex, timeline, re.M | re.S)
    if not dumps or len(dumps) != timeline.count('SF_BEGIN'):
        raise ValueError('no complete layer history')
    records = {}
    previous = None
    periods = set()
    target = dumps[0][0]
    if not re.fullmatch(r'SurfaceView.*org\.gorevival\.xr14\.(shared|cap).*BLAST.*', target):
        raise ValueError('expected probe SurfaceView')
    for name, raw in dumps:
        if name != target:
            raise ValueError('layer changed')
        lines = raw.strip().splitlines()
        periods.add(int(lines[0]))
        current = set()
        for line in lines[1:]:
            d, p, r = map(int, line.split())
            if not (0 < p < 2**62 and 0 < r < 2**62 and 0 < d <= p):
                continue
            if records.setdefault(p, (d,r)) != (d,r):
                raise ValueError('conflicting ready timestamp')
            current.add(p)
        if current:
            if previous and not previous.intersection(current):
                raise ValueError('non-overlapping display windows')
            previous = current
    period, = periods
    stamps = sorted(records)
    if not stamps or period <= 0:
        raise ValueError('no usable presentation records')
    groups = [list(g) for _, g in groupby(stamps, key=records.get)]
    longest = max(groups, key=len)

    def cadence(seq):
        if len(seq) < 2:
            return None
        return median(b-a for a,b in zip(seq, seq[1:]))

    return dict(nominalPeriodNs=period, displayRecords=len(stamps),
                distinctDesiredReady=len(set(records.values())), medianIntervalNs=cadence(stamps),
                longestSameStampRun=len(longest), sameStampMedianIntervalNs=cadence(longest),
                sameStampDurationNs=longest[-1]-longest[0])


if __name__ == '__main__':
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument('--log', type=Path)
    p.add_argument('--timeline', type=Path)
    args = p.parse_args()
    if not args.log and not args.timeline:
        p.error('provide --log, --timeline or both')
    result = {}
    if args.log:
        result['vulkan'] = probe(args.log.read_text(errors='replace'))
    if args.timeline:
        result['surfaceFlinger'] = layer(args.timeline.read_text(errors='replace'))
    print(json.dumps(result, indent=2))
