#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""Check deliberate one-scan warp deferrals on the Pacific 72 Hz grid."""
import argparse
from collections import Counter
import json
from pathlib import Path
import re
from history import SCAN, intervals, read_history


def markers(log):
    """XR_RECOVER is logged after returning the post six entries behind it."""
    row = None
    for line in log.split('Prism eye=')[-1].splitlines():
        if line.startswith('PacificXR XR_HISTORY row '):
            row = int(line.split()[3])
        if line.startswith('PacificXR XR_RECOVER '):
            pair = re.fullmatch(r'PacificXR XR_RECOVER pair=(\d+)\s*', line)
            if not pair or row is None:
                raise ValueError('orphan or malformed recovery marker')
            yield row+6, int(pair[1])
            row = None


def followup(layer, events, anchors):
    """Group layer intervals by distance from an exactly matched deferral."""
    assigned = {}
    tails = 0
    for event, start in anchors:
        size = min(33, len(layer)-1-start)
        event['layer_intervals_observed'] = size
        event['layer_losses'] = []
        tails += size < 33
        for offset in range(size):
            # A genuine recovery has a 64-post cooldown. Never count an
            # interval twice, even if a capture contains other anomalies.
            i = start+offset
            if i in assigned:
                raise ValueError('overlapping recovery windows')
            assigned[i] = event, offset
    groups = {k:dict(intervals=0, missing_slots=0)
              for k in ('immediate','following_1_to_8','following_9_to_32','outside')}
    for i,(a,b) in enumerate(zip(layer,layer[1:])):
        missing = max(0,round((b[0]-a[0])/SCAN)-1)
        group = 'outside'
        if i in assigned:
            event, offset = assigned[i]
            group = ('immediate' if not offset else
                     'following_1_to_8' if offset<=8 else 'following_9_to_32')
            if missing:
                event['layer_losses'].append(dict(offset=offset, missing_slots=missing))
        groups[group]['intervals'] += 1
        groups[group]['missing_slots'] += missing
    return dict(layer_anchors=len(anchors), truncated=tails,
                unmatched=len(events)-len(anchors), groups=groups)


def live_checks(log, events):
    """Require a one-to-one correspondence between live approvals and skips."""
    checks = []
    pattern = re.compile(
        r'PacificXR XR_DRAIN_CHECK pair=(\d+) rc=(-?\d+) acquire=(-?\d+) '
        r'latch=(-?\d+) first=(-?\d+) dequeue=(-?\d+) elapsed_us=(\d+) allow=([01])\s*')
    for line in log.split('Prism eye=')[-1].splitlines():
        if not line.startswith('PacificXR XR_DRAIN_CHECK '):
            continue
        match = pattern.fullmatch(line)
        if not match:
            raise ValueError('malformed live check')
        pair, rc, acquire, latch, first, dequeue, elapsed, allow = map(int, match.groups())
        if checks and checks[-1]['pair'] >= pair:
            raise ValueError('duplicate or unordered live check')
        if allow and ((rc, acquire, latch, first, dequeue) != (0, 1, -2, -2, -2)
                      or elapsed > 4000):
            raise ValueError('inconsistent live approval')
        checks.append(dict(pair=pair, rc=rc, acquire=acquire, latch=latch, first=first,
                           dequeue=dequeue, elapsed_us=elapsed, allowed=bool(allow)))
    if checks and ([r['pair'] for r in checks if r['allowed']] !=
                   [e['pair'] for e in events]):
        raise ValueError('live approvals disagree with recovery markers')
    return dict(checked=len(checks), vetoed=sum(not r['allowed'] for r in checks),
                queries=checks)


def check_recovery(log, timeline):
    frames = read_history(log)
    by_id = {f.id:f for f in frames}
    holes = [dict(after=a.id, before=b.id) for a,b in zip(frames,frames[1:])
             if b.id!=a.id+1]
    layer = intervals(timeline)
    shown = {p:(i,r) for i,(p,_,r) in enumerate(layer)}
    counts = Counter()
    events = []
    anchors = []
    for n, pair in markers(log):
        item = dict(post=n, pair=pair, layer_verified=False)
        events.append(item)
        a, b = by_id.get(n), by_id.get(n+1)
        # An unrelated startup hole cannot identify any missing recovery
        # attempt. Report it, then insist on all eight IDs for each observed
        # intervention. A log ending early is classified separately.
        if any(k not in by_id for k in range(n-6, min(n+1, frames[-1].id)+1)):
            raise ValueError('missing post IDs in recovery window')
        if a is not None and a.pair != pair:
            raise ValueError('pair disagrees with delayed post ID')
        # Retrospective guard check. Timestamps learned several posts
        # later cannot certify the state of a native-window query at N.
        previous = by_id.get(n-2)
        if (a and previous and not a.status and not previous.status and
                a.swap>=a.sample>0 and previous.latch>0):
            item['recent_latch_before_swap_ms'] = round((a.swap-previous.latch)/1e6,3)
            item['recent_latched_by_swap'] = previous.latch<=a.swap
        if a and not a.status and a.ready>0 and a.latch>0 and a.present>a.latch:
            hit = shown.get(a.present)
            if hit and hit[1]==a.ready:
                anchors.append((item, hit[0]))
        if a is None or b is None:
            outcome = 'incomplete_tail'
        elif any(f.status or f.sample<=0 or f.ready<=0 or f.latch<=0 or
                 f.present<=f.latch for f in (a,b)):
            outcome = 'unavailable_post'
        else:
            i = shown.get(a.present)
            j = shown.get(b.present)
            if (i and i[1]!=a.ready) or (j and j[1]!=b.ready):
                outcome = 'layer_conflict'
            elif b.present<=a.present or (i and j and j[0]!=i[0]+1):
                outcome = 'unexpected_order'
            else:
                age = a.present-a.sample
                after = b.present-b.sample
                gap = b.present-a.present
                step = b.begin-a.begin
                item.update(layer_verified=bool(i and j), pair_change=b.pair-a.pair,
                            age_ms=round(age/1e6,3), after_ms=round(after/1e6,3),
                            post_interval_ms=round(step/1e6,3),
                            present_interval_ms=round(gap/1e6,3))
                if gap>=1.5*SCAN:
                    outcome = 'missing_scan'
                elif not (1.5*SCAN <= step < 2.5*SCAN):
                    outcome = 'unexpected_post_interval'
                elif b.pair!=a.pair+1:
                    outcome = 'unexpected_source_change'
                elif age<=3*SCAN:
                    outcome = 'no_proven_surplus'
                elif not 2*SCAN<after<35000000 or abs(gap-SCAN)>500000:
                    outcome = 'outside_target'
                else:
                    outcome = 'recovered'
        item['outcome'] = outcome
        counts[outcome] += 1
        if item['layer_verified']:
            counts['verified_'+outcome] += 1
    return dict(markers=len(events), live=live_checks(log, events),
                counts=dict(counts), history_holes=holes,
                followup=followup(layer, events, anchors), events=events)


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('log', type=Path)
    parser.add_argument('timeline', type=Path)
    args = parser.parse_args()
    print(json.dumps(check_recovery(args.log.read_text(errors='replace'),
                                    args.timeline.read_text()), indent=2))
