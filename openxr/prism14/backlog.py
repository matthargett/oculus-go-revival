# SPDX-License-Identifier: GPL-3.0-only
"""Separate old poses, gaps, superseded posts and observations of queued ready frames."""
import argparse
import csv
from pathlib import Path
from statistics import median
import sys
from history import join, read_history, SCAN

def analyze(log, timeline):
    stats, matched = join(log,timeline)
    if not stats['valid_latches'] or stats['unreported_ids'] or stats['history_errors']:
        raise ValueError('need complete frame IDs and latches')
    frames = {f.id:f for f in read_history(log)}
    # When a layer goes missing there is no actual latch for its empty slot.
    # Approximate the opportunity from its own observed typical present latency.
    typical = round(median(p-f.latch for p,d,f in matched if f.latch>0))
    if not 0 < typical < 2*SCAN:
        raise ValueError('unexpected latch-to-present timing')
    for (prev,_,a),(t,_,b) in zip(matched,matched[1:]):
        elapsed = round((t-prev)/SCAN)
        if elapsed<1:
            raise ValueError('unexpected nonpositive interval')
        # Include intervening worker posts. A superseded buffer can have a
        # missing ready fence. Count that as unknown, never as a late GPU.
        attempts=[frames[i] for i in range(a.id+1,b.id+1)]
        if any(f.present>0 for f in attempts[:-1]):
            raise ValueError('intervening presentation absent from layer history')
        ages=[(prev+j*SCAN)-a.sample for j in range(1,elapsed)]
        ready=[f.ready for f in attempts if f.ready>0]
        unknown=len(attempts)-len(ready)
        first=min(ready)
        slack=prev+SCAN-typical-first
        yield dict(previous_id=a.id,id=b.id, pair=b.pair,
                   new_pair=int(a.pair!=b.pair),unseen_pairs=max(0,b.pair-a.pair-1),
                   missed=elapsed-1,skipped_posts=len(attempts)-1,
                   pending_fences=unknown,valid_previous=int(a.latch>0),
                   ready_at_previous=int(b.ready<=a.latch),
                   any_ready_at_previous=int(first<=a.latch),
                   estimated_first_opportunity_slack_ns=slack,
                   pose_age_ns=t-b.sample, old_held_ticks=sum(v>3*SCAN for v in ages))

def summary(rows):
    gaps=[v for v in rows if v['missed']]
    def total(name):return sum(v[name] for v in rows)
    return dict(intervals=len(rows),gaps=len(gaps),missing_slots=total('missed'),
            skipped_posts=total('skipped_posts'),unseen_pairs=total('unseen_pairs'),
            unknown_acquires=total('pending_fences'),
            valid_previous=total('valid_previous'),
            next_ready_at_previous_latch=total('ready_at_previous'),
            early_gaps=sum(g['estimated_first_opportunity_slack_ns']>=1_000_000 for g in gaps),
            late_gaps=sum(not g['pending_fences'] and
                          g['estimated_first_opportunity_slack_ns']<=-1_000_000 for g in gaps),
            estimated_old_held_ticks=total('old_held_ticks'))

if __name__=='__main__':
    cli=argparse.ArgumentParser(description=__doc__)
    cli.add_argument('directories',type=Path,nargs='+')
    cli.add_argument('--detail',action='store_true')
    args=cli.parse_args()
    writer=None
    for path in args.directories:
        for app in ('vulkan','gles','dawn'):
            rows=list(analyze((path/(app+'.log')).read_text(errors='replace'),
                              (path/('timeline-'+app)).read_text()))
            for data in rows if args.detail else [summary(rows)]:
                rec=dict(trial=path.name,app=app,**data)
                if writer is None:
                    writer=csv.DictWriter(sys.stdout,fieldnames=list(rec))
                    writer.writeheader()
                writer.writerow(rec)
