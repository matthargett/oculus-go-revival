# SPDX-License-Identifier: MIT
"""Split consecutive app frame intervals in the same windows as pickup.py."""

import argparse
import json
from pathlib import Path
from statistics import mean

from pickup import pickups
from timing import app_events, stats


def split(frames):
    draw, gap, cycle = [], [], []
    skipped = 0
    for a, b in zip(frames, frames[1:]):
        if b.client != a.client + 1:
            skipped += 1
            continue
        if not a.begin <= a.delivered <= b.begin:
            raise ValueError('overlapping or reversed app events')
        draw.append(a.delivered - a.begin)
        gap.append(b.begin - a.delivered)
        cycle.append(b.begin - a.begin)

    def summary(values):
        if not values:
            return None
        return dict(mean=round(mean(values) / 1e6, 3), p50_p95_max=stats(values))

    return dict(intervals=len(cycle), skipped=skipped, begin_to_delivery_ms=summary(draw),
                delivery_to_begin_ms=summary(gap), cycle_ms=summary(cycle))


def report(log):
    events, _ = app_events(log)
    for window in pickups(log):
        rows = [e for e in events if window['start_ns'] <= e.predicted <= window['end_ns']]
        yield dict(window=window['window'], mode=window['mode'], **split(rows))


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('log', type=Path)
    for row in report(parser.parse_args().log.read_text(errors='replace')):
        print(json.dumps(row))
