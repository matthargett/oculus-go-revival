#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""What portion of slow first-eye mutex waits overlaps the present call?"""
import argparse
import json
from pathlib import Path

from collections import Counter
from history import distribution, read_history
from fence import ms, present_times, presentations, read, tickets


def overlap(a,b,c,d):
    return max(0,min(b,d)-max(a,c))


def classify(log,report):
    log = log.split('Prism eye=')[-1]
    h = read_history(log)
    attempts = tickets(log)
    timing,coverage = presentations(log,h)
    if not coverage:
        raise ValueError('missing XR_PRESENT instrumentation')
    summary = Counter()
    by_id = {f.id:f for f in h}
    impacted = {g['post'] for g in report['gaps'] if g['group']=='pending'}
    if report['presents'] != coverage or len(attempts)!=report['counts']['tickets']:
        raise ValueError('mismatched inputs')
    direct = {r['pair']:r for r in report['tickets']['details']} if report['tickets'] else {}
    rows = []
    waits,overlaps = [],[]
    for t in attempts.values():
        gate = t.locked-t.enter
        if gate < 5000000:
            continue
        spans = [(j,p,overlap(t.enter,t.locked,p.enter,p.returned)) for j,p in timing.items()
                 if t.enter < p.returned and p.enter < t.locked]
        spent = sum(x for _,_,x in spans)
        if spent > gate:
            raise ValueError('overlapping present intervals')
        row = dict(pair=t.pair,gate_ms=ms(gate),overlap_ms=ms(spent),order=direct[t.pair].get('order'),
                   due_lead_ms=ms(t.due-t.locked) if t.due else None,waited=t.waited,timeout=t.timeout)
        summary['long_gate'] += 1
        summary['at_least_half'] += 2*spent >= gate
        summary['early'] += t.due > t.locked
        summary['no_due'] += t.due == 0
        row['overlaps'] = []
        for j,p,amount in spans:
            previous = by_id.get(j-1)
            row['overlaps'].append(dict(post=j,repeat=(previous.pair==p.pair if previous else None),
                                        duration_ms=ms(p.returned-p.enter),overlap_ms=ms(amount),
                                        next_pending=[n for n in (j+1,j+2) if n in impacted]))
        rows.append(row)
        waits.append(gate)
        overlaps.append(spent)
    longest = Counter(max(t,key=t.get) for t in map(present_times,timing.values()))
    return dict(counts=summary,gate_ms=distribution(waits),overlap_ms=distribution(overlaps),
                fraction=round(sum(overlaps)/sum(waits),4) if waits else None,
                longest_phase=longest,details=rows)


if __name__=='__main__':
    cli=argparse.ArgumentParser(description=__doc__)
    cli.add_argument('log',type=Path)
    cli.add_argument('report',type=Path,help='single file result of fence.py --inputs')
    args=cli.parse_args()
    print(json.dumps(classify(read(args.log).decode(errors='replace'),json.loads(args.report.read_text())),indent=2))
