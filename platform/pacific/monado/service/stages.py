#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Account for every stage of a Pacific warp and join exact SF presentation gaps."""
import argparse
from bisect import bisect_right
import math
from collections import Counter, namedtuple
import json
from pathlib import Path
import re

from audit import feedback, history, SLOP
from deadline import ms, target
from timing import read_log, SCAN


STAGES = ('lookup', 'views', 'begin', 'dispatch', 'end', 'fence', 'prepare',
          'hint', 'queue_lock', 'queue_submit', 'present')
Stats = namedtuple('Stats', 'system pose first_cpu last_cpu voluntary involuntary minor major wall cpu')


def stages(log):
    records = {}
    for m in re.finditer(r'\bPacificM Z ([^\n]*)', log):
        values = list(map(int, m[1].split()))
        if len(values) != 8 + 2*len(STAGES) or min(values[4:]) < 0:
            raise ValueError('invalid Z record')
        n = Stats(*values[:8], values[8::2], values[9::2])
        if n.pose in records:
            raise ValueError('duplicate pose')
        records[n.pose] = n
    return records


def frequencies(text):
    """Read mono ftrace cpu_frequency notifications. Paired cores share a policy."""
    if re.search(r'\bLOST \d+ EVENTS|trace=(?:lost|full)|sf=malformed|\bunavailable power/cpu_frequency\b', text):
        raise ValueError('missing CPU transitions')
    events = {0: [], 1: []}
    pattern = r'\b(\d+)\.(\d{1,9}):\s+cpu_frequency:\s+state=(\d+)\s+cpu_id=(\d+)'
    for line in text.splitlines():
        if ': cpu_frequency:' not in line:
            continue
        m = re.search(pattern, line)
        if not m:
            raise ValueError('invalid cpu_frequency event')
        seconds, fraction, khz, cpu = m.groups()
        t = int(seconds)*10**9+int(fraction.ljust(9, '0'))
        if not 0 <= int(cpu) <= 3 or not 0 < int(khz) <= 3000000:
            raise ValueError('not a Pacific CPU frequency')
        events[int(cpu)//2].append((t, int(khz)))

    for key, values in events.items():
        # A change can report both cores, sometimes a few microseconds apart.
        merged = []
        for event in sorted(values):
            if not merged or merged[-1][1] != event[1]:
                merged.append(event)
        events[key] = merged
    if not any(events.values()):
        raise ValueError('no cpu_frequency events')
    return events


def clock_bins(rows, traces, shown, dropped, delayed, text):
    """Classify stable endpoint placements during pose through QueueSubmit."""
    events = frequencies(text)
    summary = {}
    samples = {}
    for i in sorted(set(shown) | dropped):
        s, w = traces[i], rows[i]
        if s.first_cpu not in range(4) or s.last_cpu not in range(4):
            label = 'unknown_cpu'
        elif s.first_cpu//2 != s.last_cpu//2:
            label = 'migrated'
        else:
            c = s.first_cpu//2
            ts = events[c]
            when = w.pose+sum(s.wall[:10])
            j = bisect_right(ts, (w.pose, math.inf))
            if not j:
                label = 'unknown_khz'
            elif j < len(ts) and ts[j][0] <= when:
                label = 'transition'
            else:
                label = f'policy{2*c}_{ts[j-1][1]}kHz'
        summary.setdefault(label, []).append(i)
        samples[i] = label
    return samples, {k: dict(frames=len(ids), dropped=sum(i in dropped for i in ids),
                             first_delayed=sum(i in delayed for i in ids),
                             pose_submit_ms=ms(sum(traces[i].wall[:8]) for i in ids),
                             cpu_ms=ms(sum(traces[i].cpu[:8]) for i in ids))
                     for k, ids in summary.items()}


def classify(rows, sf):
    """The missed scan, preceding late display, and dropped successor can differ."""
    index = {w.desired-SLOP:w for w in rows.values()}
    if len(index) != len(rows):
        raise ValueError('duplicate desired time')
    shown, dropped, intervals = {}, set(), []
    for a, b in history(sf, index):
        i, j = index[a.desired].system, index[b.desired].system
        if i >= j or a.layer != b.layer:
            raise ValueError('bad SF record order')
        if j-i > len(rows) or any(k not in rows for k in range(i+1, j)):
            continue
        for k, event in ((i, a), (j, b)):
            w = rows[k]
            if (event.ready < w.submit or event != shown.setdefault(k, event) or
                    (not w.status and (0 < w.present < 2**62 and w.present != event.present or
                                       0 < w.acquire < 2**62 and w.acquire != event.ready))):
                raise ValueError('conflicting display history')
        dropped.update(range(i+1, j))
        missed = round((b.present-a.present)/SCAN)-1
        if missed > 0:
            intervals.append((i, j, missed))
    if not shown or dropped.intersection(shown):
        raise ValueError('missing or inconsistent SF pairs')
    return shown, dropped, intervals


def summary(ids, records):
    data = [records[i] for i in sorted(ids)]
    times = {}
    for i, name in enumerate(STAGES):
        times[name] = dict(wall=ms(s.wall[i] for s in data), cpu=ms(s.cpu[i] for s in data),
                           wall_minus_cpu=ms(s.wall[i]-s.cpu[i] for s in data))
    return dict(count=len(data), phases_ms=times, first_cpu=dict(Counter(s.first_cpu for s in data)),
                last_cpu=dict(Counter(s.last_cpu for s in data)),
                changed_cpu=sum(s.last_cpu != s.first_cpu for s in data),
                pose_to_submit_ms=ms(sum(s.wall[:8]) for s in data),
                pose_to_submit_cpu_ms=ms(sum(s.cpu[:8]) for s in data),
                pose_to_submit_over_2ms=sum(sum(s.wall[:8]) > 2000000 for s in data),
                over_1ms_off_cpu_estimate=sum(sum(s.wall[:8])-sum(s.cpu[:8]) > 1000000 for s in data),
                voluntary_switches=sum(s.voluntary for s in data),
                involuntary_switches=sum(s.involuntary for s in data),
                minor_faults=sum(s.minor for s in data), major_faults=sum(s.major for s in data),
                with_voluntary_switch=sum(s.voluntary > 0 for s in data),
                with_involuntary_switch=sum(s.involuntary > 0 for s in data))


def report(log, sf, start=None, end=None, pulse=None, allow_missing_shown=False):
    groups, _, _ = read_log(log)
    if len(groups) != 1:
        raise ValueError('use a single window and mode')
    windows = re.findall(r'\bDirectAHB window=(\d+),(\d+)', log)
    if len(windows) > 1:
        raise ValueError('multiple benchmarks')
    a, b = map(int, windows[0]) if windows else (0, 2**63-1)
    a = a if start is None else start
    b = b if end is None else end
    rows = {w.system:w for w in groups[0][2] if w.ok and w.source > 0 and w.warp and w.layers and a <= w.pose <= b}
    raw = stages(log)
    shown, dropped, gaps = classify(rows, sf)
    gap_neighbors = {k for i, j, _ in gaps for k in (i,j)}
    missing = []
    records = {}
    for i, w in rows.items():
        s = raw.get(w.pose)
        if s is None and allow_missing_shown and i in shown and i not in gap_neighbors:
            missing.append(i)
            continue
        if not s or s.system != i:
            raise ValueError(f'no matching Z sample for {i}')
        if sum(s.wall[:8]) != w.submit-w.pose or sum(s.wall[8:]) != w.queued-w.submit:
            raise ValueError('Z totals disagree with W timestamps')
        records[i] = s
    shown_records = shown.keys() - set(missing)
    if not shown_records:
        raise ValueError('no measured display rows')
    clocks, _ = feedback(log)
    # First absent frame in each long interval. With no gap in system IDs,
    # the second displayed frame itself was delayed by one or more scans.
    delayed = {i+1 for i, j, n in gaps}
    labels, bins = clock_bins(rows, records, shown_records, dropped, delayed, pulse) if pulse else ({}, None)
    details = []
    for i in sorted(delayed | dropped):
        s, w = records[i], rows[i]
        clock = clocks.get(w.desired)
        edge = target(clock, w.submit)
        ready = shown[i].ready if i in shown else w.acquire
        valid = (i in shown or not w.status) and w.submit <= ready < 2**62
        details.append(dict(system=i, pose_ns=w.pose, dropped=i in dropped, follows_gap_start=i in delayed,
                            wake_to_pose_ns=w.pose-clock.wake if edge else None,
                            submit_budget_ns=edge-w.submit if edge else None, gpu_ns=w.gpu,
                            acquire_margin_ns=edge-ready if valid and edge else None,
                            acquire_minus_submit_gpu_ns=ready-w.submit-w.gpu if valid and w.gpu>0 else None,
                            clock=labels.get(i), counters=s._asdict()))
    return dict(start_ns=a, end_ns=b, measured=len(rows), covered=len(shown)+len(dropped),
                frequency_bins=bins, missing_scans=sum(n for i,j,n in gaps), long_intervals=gaps,
                dropped=summary(dropped, records), first_delayed=summary(delayed, records),
                missing_shown_stages=missing, displayed=summary(shown_records, records), stage_order=STAGES, details=details)


if __name__ == '__main__':
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument('log', type=Path)
    p.add_argument('sf', type=Path)
    p.add_argument('--pulse', type=Path)
    p.add_argument('--start-ns', type=int)
    p.add_argument('--end-ns', type=int)
    p.add_argument('--allow-missing-shown', action='store_true',
                   help='exclude and list missing Z rows only on displays away from gaps')
    args = p.parse_args()
    print(json.dumps(report(args.log.read_text(errors='replace'), args.sf.read_text(),
                            args.start_ns, args.end_ns,
                            args.pulse.read_text(errors='replace') if args.pulse else None,
                            args.allow_missing_shown), indent=2))
