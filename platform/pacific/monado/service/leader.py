#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Join filtered SurfaceFlinger scheduler events to display misses."""
from bisect import bisect_left, bisect_right
from collections import Counter, namedtuple
import argparse
import json
from pathlib import Path
import re

from audit import feedback
from deadline import ms, target
from missed import report as misses
from timing import SCAN, read_log
from stages import frequencies, classify

Entry = namedtuple('Entry', 'timestamp cpu action state priority peer')


def records(text):
    if re.search(r'LOST \d+ EVENTS|trace=(?:lost|full)|sf=malformed|sf=unavailable', text):
        raise ValueError('incomplete scheduling trace')
    pids = re.findall(r'(?m)^sf=(\d+)$', text)
    if len(pids) != 1:
        raise ValueError('no unique SurfaceFlinger PID')
    result = []
    for line in text.splitlines():
        if not line.startswith('SL '):
            continue
        _, stamp, core, action, state, prio, peer = line.split()
        if not re.fullmatch(r'\d+\.\d{1,9}', stamp):
            raise ValueError('invalid timestamp')
        seconds, fraction = stamp.split('.')
        t = int(seconds)*10**9+int(fraction.ljust(9,'0'))
        if int(core) not in range(4) or action not in ('I','O','W') or len(state) != 1:
            raise ValueError('invalid scheduler state')
        result.append(Entry(t, int(core), action, state, int(prio), int(peer)))
    if len(result) < 2:
        raise ValueError('insufficient scheduler trace')
    return int(pids[0]), sorted(result, key=lambda r:r.timestamp)


def intervals(events):
    """Attribute only bracketed intervals. Keep any ambiguous transitions."""
    spans = []
    for left, right in zip(events, events[1:]):
        if left.timestamp >= right.timestamp:
            continue
        label = 'unknown'
        if left.action == 'I' and right.action == 'O' and left.cpu == right.cpu:
            label = 'running'
        elif left.action == 'W' and right.action == 'I':
            label = 'wake_wait'
        elif left.action == 'O':
            if left.state == 'R' and right.action == 'I':
                label = 'preempted'
            elif left.state != 'R' and right.action == 'W':
                label = 'sleep' if left.state == 'S' else 'blocked'
        spans.append((left.timestamp, right.timestamp, label, left))
    return spans


def window(spans, index, lo, hi, clocks=None):
    if not index or hi <= lo or lo < spans[0][0] or hi > spans[-1][1]:
        return None
    j = bisect_right(index, lo)-1
    totals, cores, policies, wakeups = Counter(), Counter(), Counter(), []
    max_wait = max_run = 0
    for k in range(j, bisect_left(index, hi)):
        a, b, state, e = spans[k]
        t, end = max(lo, a), min(hi, b)
        elapsed = end-t
        totals[state] += elapsed
        if state in ('preempted','wake_wait'):
            max_wait = max(max_wait, elapsed)
        if state == 'running':
            cores[e.cpu] += elapsed
            max_run = max(max_run, elapsed)
            if clocks:
                events = clocks[e.cpu//2]
                n = bisect_right(events, (t, float('inf')))
                while t < end:
                    stop = min(end, events[n][0]) if n < len(events) else end
                    label = events[n-1][1] if n else 'unknown'
                    policies[label] += stop-t
                    t = stop
                    n += 1
        if e.action == 'W' and t >= lo:
            wakeups.append(a-lo)
    if sum(totals.values()) != hi-lo:
        raise ValueError('overlap or missing time')
    return dict(window_ns=hi-lo, states_ns=dict(totals), cpu_ns=dict(cores),
                requested_khz_ns=dict(policies), wake_offsets_ns=wakeups,
                max_run_ns=max_run, max_wait_ns=max_wait)


def report(log, sf, text):
    pid, events = records(text)
    spans = intervals(events)
    index = [s[0] for s in spans]
    base = misses(log, sf)
    clocks = frequencies(text) if ': cpu_frequency:' in text else None
    for row in base['events']:
        edge = row.get('edge_ns', row['previous_present_ns'])
        row['slot'] = window(spans, index, edge, edge+SCAN, clocks)
        if row.get('edge_latch_ns', 0) > 0:
            end = edge+row['edge_latch_ns']
            row['to_latch'] = window(spans, index, edge, end, clocks)
            if row['latch_first_ns'] > 0:
                row['latch_to_first'] = window(spans, index, end, end+row['latch_first_ns'], clocks)
    def stats(data):
        def waits(d):
            states=d['states_ns']
            return states.get('preempted',0) + states.get('wake_wait',0)

        return dict(count=len(data),
                    state_ms={s:ms(d['states_ns'].get(s,0) for d in data)
                              for s in ('running','wake_wait','preempted','blocked','sleep','unknown')},
                    runnable_ms=ms(map(waits,data)), runnable_over_5ms=sum(waits(d)>5000000 for d in data),
                    full_sleep=sum(d['states_ns'].get('sleep')==SCAN for d in data),
                    below_400mhz=sum(any(k!='unknown' and int(k)<400000 for k in d['requested_khz_ns'])
                                    for d in data) if clocks else None)

    counts = {k:stats([e['slot'] for e in base['events'] if e['bucket']==k and e['slot']])
              for k in base['buckets']}
    counts['ready_by_previous'] = stats([e['slot'] for e in base['events']
                                         if e['bucket']=='ready' and e['slot']
                                         and e['acquire_margin_vs_previous_ns']>=0])
    # Same one-period window after the predicted target on ordinary displays.
    windows = re.findall(r'\bDirectAHB window=(\d+),(\d+)', log)
    a,b = map(int,windows[0]) if windows else (0,2**63-1)
    groups,_,_=read_log(log)
    rows={w.system:w for w in groups[0][2] if w.ok and w.warp and w.layers and w.source>0 and a<=w.pose<=b}
    shown,_,_=classify(rows,sf)
    timing,_=feedback(log)
    ordinary=[]
    for i in shown.keys() - {e['system'] for e in base['events']}:
        w=rows[i]
        edge=target(timing.get(w.desired),w.submit)
        if edge:
            slot=window(spans,index,edge,edge+SCAN,clocks)
            if slot:
                ordinary.append(slot)
    counts['ordinary']=stats(ordinary)
    return dict(pid=pid, samples=len(events), start_ns=events[0].timestamp,
                end_ns=events[-1].timestamp, unknown_spans=sum(s[2]=='unknown' for s in spans),
                covered=sum(e['slot'] is not None for e in base['events']),
                counts=counts, events=base['events'])


if __name__ == '__main__':
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument('log', type=Path)
    p.add_argument('sf', type=Path)
    p.add_argument('pulse', type=Path)
    args = p.parse_args()
    print(json.dumps(report(args.log.read_text(errors='replace'), args.sf.read_text(),
                            args.pulse.read_text(errors='replace')), indent=2))
