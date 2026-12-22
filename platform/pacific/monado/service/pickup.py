# SPDX-License-Identifier: MIT
"""Audit a single projection client against Monado compositor source timestamps."""

import argparse
import json
import re
from pathlib import Path

from timing import read_log, stats


def pickups(log, duration_ns=10_000_000_000):
    """Bound a display interval by the first use of its final stereo source."""
    groups, _, fences = read_log(log)
    holds = [tuple(map(int, s.split())) for s in re.findall(r'\bPacificM H ([^\n]+)', log)]
    if duration_ns <= 0:
        raise ValueError('duration must be positive')
    for number, mode, rows in groups:
        active = [w for w in rows if w.ok and w.layers and w.source > 0]
        if not active:
            continue
        end = next(w.pose for w in active if w.source == active[-1].source)
        start = end - duration_ns
        if start < active[0].pose:
            continue
        observed = [w for w in rows if start <= w.pose <= end]
        warp_gaps = sum(b.system-a.system-1 for a, b in zip(observed, observed[1:]))
        window = [v for v in fences if v.mode == mode and start <= v.before and v.scheduled <= end]
        if not window:
            continue
        if any(not (v.before <= v.after <= v.scheduled) for v in window):
            raise ValueError('invalid fence timestamps')
        if any(a.display >= b.display or a.scheduled > b.scheduled for a, b in zip(window, window[1:])):
            raise ValueError('expected a single ordered client')
        sources = {w.source for w in active}
        # A source missing at the very end can still be waiting for its first pickup.
        unseen = [v for v in window if v.display not in sources]
        # A gap cannot negate a positive match. Never classify a source
        # as lost when the missing record might contain it.
        if warp_gaps and unseen:
            raise ValueError('incomplete compositor history')
        skipped = [v for v in unseen if v.display < active[-1].source]
        skipped_ids = {v.display for v in skipped}
        gaps = [b.scheduled-a.scheduled for a, b in zip(window, window[1:]) if a.display in skipped_ids]
        trials = [(old, left, right, cleared) for old, new, left, right, cleared in holds
                  if start <= left <= right <= end]
        yield dict(window=number, mode=mode, start_ns=start, end_ns=end, fences=len(window),
                   missing_warp_records=warp_gaps,
                   late=sum(v.scheduled > v.display for v in window),
                   absent_from_warps=len(skipped), unresolved=len(unseen)-len(skipped),
                   next_observed_schedule_ms=stats(gaps), scheduled_minus_display_ms=stats(
                       v.scheduled-v.display for v in window),
                   holds=len(trials), cleared=sum(t[3] for t in trials),
                   held_source_in_warps=sum(t[0] in sources for t in trials),
                   hold_ms=stats(right-left for _, left, right, _ in trials))


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('log', type=Path)
    for record in pickups(parser.parse_args().log.read_text(errors='replace')):
        print(json.dumps(record))
