# SPDX-License-Identifier: GPL-3.0-only
"""Follow pending layer posts through the preceding GPU batch on the same queue."""
import argparse
import json
from pathlib import Path
from statistics import median

from fence import archive


def span(values):
    if not values:
        return None
    return dict(min=min(values), median=round(median(values), 4), max=max(values))


def summarize(report):
    gaps = [g for g in report['gaps'] if g['group'] == 'pending']
    at_latch = [g for g in gaps if g['flags'].get('pending_at_latch_group')]
    eligible = [g for g in at_latch if g['flags'].get('prior_ready') is False
                and g['flags'].get('prior_unknown') is False]
    covered = [g for g in eligible if g['flags'].get('contiguous')]
    # Use one common cohort for every comparison. Producer overlap is in
    # GPU active ticks. The latch and retirement markers use the host clock.
    metrics = ('warp_wait', 'producer_overlap', 'wait_outside_producer',
               'producer_work', 'warp_work', 'retire_to_ready', 'ready_minus_latch_group')
    waits = sum(g['ms']['warp_wait'] for g in covered)
    overlap = sum(g['ms']['producer_overlap'] for g in covered)
    return dict(
        traced_gaps=len(report['gaps']), pending_gaps=len(gaps),
        missing_latch_marker=sum('ready_minus_latch_group' not in g['ms'] for g in gaps),
        pending_at_latch=len(at_latch), no_earlier_ready_or_unknown_at_commit=len(eligible),
        covered_gaps=len(covered), covered_slots=sum(g['missing'] for g in covered),
        sampled_producer=sum(bool(g['flags'].get('sampled_producer')) for g in covered),
        queued_next_pair=sum(bool(g['flags'].get('queued_next_pair')) for g in covered),
        producer_share_of_wait_pct=round(100*overlap/waits, 3) if waits else None,
        ms={k:span([g['ms'][k] for g in covered]) for k in metrics})


if __name__ == '__main__':
    cli = argparse.ArgumentParser(description=__doc__)
    cli.add_argument('capture', type=Path, nargs='+')
    args = cli.parse_args()
    for path in args.capture:
        print(json.dumps(dict(capture=str(path.parent.name+'/'+path.name),
                              **summarize(archive(path)))))
