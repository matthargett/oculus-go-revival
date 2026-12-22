#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Locate the earliest long interval from adjacent Pacific display fences, with or without Z rows."""
import argparse
from bisect import bisect_right
from collections import Counter
import json
import math
from pathlib import Path
import re
from statistics import median

from audit import feedback
from client import parse_calls
from deadline import ms, target
from stages import classify, stages
from timing import read_log


PHASES = ('wake_to_pose', 'pose_to_submit', 'submit_acquire_minus_gpu', 'gpu')


def producer_work(log):
    """Bracket the DirectAHB producer only between wait-image and release-image."""
    if 'DirectAHB active=' not in log or 'PacificM R ' not in log:
        return []
    streams, _ = parse_calls(log)
    if len(streams) != 1:
        return []
    calls = next(iter(streams.values()))
    return [(a.end, b.start) for a, b in zip(calls, calls[1:]) if a.api == 'I' and b.api == 'R']


def report(log, sf, start=None, end=None, *, window=None):
    groups, _, _ = read_log(log)
    windows = re.findall(r'\bDirectAHB window=(\d+),(\d+)', log)
    if window is not None:
        if windows:
            raise ValueError('use the native DirectAHB trial window')
        groups = [g for g in groups if g[0] == window]
    if len(groups) != 1 or len(windows) > 1:
        raise ValueError('use a single mode and window')
    lo, hi = map(int, windows[0]) if windows else (0, 2**63-1)
    lo, hi = lo if start is None else start, hi if end is None else end
    rows = {w.system:w for w in groups[0][2] if w.ok and w.warp and w.layers and w.source > 0 and lo <= w.pose <= hi}
    shown, dropped, gaps = classify(rows, sf)
    delayed = {i+1 for i, j, n in gaps}
    clocks, _ = feedback(log)
    stage = stages(log)
    work = producer_work(log)
    parts, edges, ready, latched = {}, {}, {}, {}
    for i in shown.keys() | dropped:
        w = rows[i]
        c = clocks.get(w.desired)
        edge = target(c, w.submit)
        if edge is None:
            continue
        edges[i] = edge
        a = shown[i].ready if i in shown else w.acquire
        if i not in shown and w.status or not w.submit <= a < 2**62:
            continue
        ready[i] = a
        if 0 < w.gpu <= w.done - w.submit:
            parts[i] = (w.pose-c.wake, w.submit-w.pose, a-w.submit-w.gpu, w.gpu)
        if i in shown and not w.status and w.submit <= w.latch <= w.first <= shown[i].present:
            latched[i] = (w.latch-edge, w.first-w.latch, w.first-edge)
    ordinary = shown.keys() - delayed
    reference = [median(parts[i][k] for i in ordinary & parts.keys())
                 for k in range(len(PHASES))] if ordinary & parts.keys() else None
    baseline = {name:ms(latched[i][k] for i in ordinary & latched.keys())
                for k, name in enumerate(('edge_latch', 'latch_first', 'edge_first'))}
    events = []
    for prev, following, missed in gaps:
        i = prev + 1
        w = rows[i]
        left = shown[prev].present
        event = dict(system=i, next_display=following, missing_scans=missed,
                     dropped=i in dropped, successor_dropped=i+1 in dropped,
                     previous_present_ns=left, bucket='unknown',
                     queue_margin_vs_previous_ns=left-w.queued,
                     done_margin_vs_previous_ns=left-w.done)
        events.append(event)
        if i not in ready:
            continue
        margin = edges[i]-ready[i]
        event.update(edge_ns=edges[i], acquire_margin_ns=margin,
                     acquire_margin_vs_previous_ns=left-ready[i])
        if i in latched:
            event.update(edge_latch_ns=latched[i][0], latch_first_ns=latched[i][1],
                         edge_first_ns=latched[i][2])
        if margin >= 0:
            event['bucket'] = 'ready'
        if i not in parts:
            continue
        event['phases_ns'] = dict(zip(PHASES, parts[i]))
        if margin < 0 and reference:
            extra = [x-y for x, y in zip(parts[i], reference)]
            event['bucket'] = PHASES[extra.index(max(extra))]
        if work:
            j = bisect_right(work, (w.submit, math.inf))-1
            event['producer_active_at_submit'] = j >= 0 and w.submit < work[j][1]
        if stage:
            s = stage.get(w.pose)
            if not s or s.system != i or sum(s.wall[:8]) != w.submit-w.pose or sum(s.wall[8:]) != w.queued-w.submit:
                raise ValueError('missing or inconsistent Z data')
            host = sum(s.wall[8:10])
            # The GPU may run before vkQueueSubmit returns. Subtract its
            # entire duration to bound time left after host return.
            event.update(first_cpu=s.first_cpu, last_cpu=s.last_cpu, host_ns=host,
                         host_wall_minus_cpu_ns=host-sum(s.cpu[8:10]),
                         after_return_lower_bound_ns=max(0, parts[i][2]-host))
    buckets = {}
    for name, count in Counter(e['bucket'] for e in events).items():
        group = [e for e in events if e['bucket'] == name]
        buckets[name] = dict(count=count, immediate_drops=sum(e['dropped'] for e in group),
                             phases_ms={k:ms(e['phases_ns'][k] for e in group if 'phases_ns' in e) for k in PHASES},
                             margin_ms=ms(e['acquire_margin_ns'] for e in group if 'acquire_margin_ns' in e))
    return dict(measured=len(rows), covered=len(shown)+len(dropped),
                missing_scans=sum(n for _, _, n in gaps), first_delayed=len(delayed),
                dropped=len(dropped), immediate_drops=len(delayed & dropped),
                reference_ns=dict(zip(PHASES, reference)) if reference else None,
                ordinary_latched=len(ordinary & latched.keys()), ordinary_ms=baseline,
                buckets=buckets, events=events)


if __name__ == '__main__':
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument('log', type=Path)
    p.add_argument('sf', type=Path)
    p.add_argument('--start-ns', type=int)
    p.add_argument('--end-ns', type=int)
    p.add_argument('--window', type=int, help='select one browser session in a multi-session log')
    args = p.parse_args()
    print(json.dumps(report(args.log.read_text(errors='replace'), args.sf.read_text(),
                            args.start_ns, args.end_ns, window=args.window), indent=2))
