#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Compare PacificM timewarp hints with actual acquisition and display fences."""
import argparse
from collections import namedtuple
import json
import math
from pathlib import Path
import re
from statistics import median

from audit import feedback, history, SLOP
from timing import read_log, SCAN

Hint = namedtuple('Hint', 'system edge gpu cost peak sent skipped errors')


def ms(values):
    """p05, median, p95 and worst observed in milliseconds."""
    x = sorted(values)
    if x:
        return [round(v / 1e6, 4) for v in
                (x[math.ceil(.05 * len(x))-1], median(x), x[math.ceil(.95 * len(x))-1], x[-1])]


def target(c, submit):
    """Same scan as pacific_deadline_edge, even for already late submissions."""
    if not c or c.source not in (1, 2) or not 13600000 <= c.period <= 14200000:
        return None
    if not 0 < c.anchor <= submit <= c.anchor + 150000000 or not 0 < c.wake <= submit <= c.wake + c.period:
        return None
    scans = (c.wake - c.anchor + 7750000 + c.period // 2) // c.period
    return c.anchor + scans * c.period


def sample_hints(log, rows):
    # Y is sampled, not per-frame. Take cumulative differences over complete
    # sampled intervals. Do not count the unobserved head and tail.
    hints = []
    for line in log.splitlines():
        m = re.search(r'\bPacificM Y (.*)', line)
        if not m:
            continue
        try:
            h = Hint(*map(int, m[1].split()))
        except (TypeError, ValueError) as exc:
            raise ValueError('invalid PacificM Y record') from exc
        if h.system not in rows:
            continue
        if not (0 <= h.cost <= h.peak and h.sent > 0 and 0 <= h.gpu <= 100000000):
            raise ValueError('invalid hint timings')
        if hints:
            prev = hints[-1]
            if (h.system <= prev.system or h.sent <= prev.sent or h.skipped < prev.skipped or
                    h.errors < prev.errors or h.sent - prev.sent > h.system - prev.system):
                raise ValueError('counter reset, duplicate or reordered hint')
        hints.append(h)
    return hints


def coverage(hints, rows, edges):
    if not hints:
        return None
    first, last = hints[0], hints[-1]
    span = last.system - first.system
    matched = [h for h in hints if h.system in edges]
    return dict(samples=len(hints), first_id=first.system, last_id=last.system,
                system_id_span=span, accepted=last.sent-first.sent,
                accepted_per_id=round((last.sent-first.sent)/span, 6) if span else None,
                skipped=last.skipped-first.skipped, errors=last.errors-first.errors,
                missing_rows=span+1-sum(first.system <= n <= last.system for n in rows),
                edges_checked=len(matched),
                edge_mismatches=sum(h.edge != edges[h.system] for h in matched),
                gpu_samples=sum(h.gpu > 0 for h in hints),
                hint_write_ms=ms(h.cost for h in hints),
                interval_peak_ms=ms(h.peak for h in hints[1:]))


def display_gaps(sf, rows, timed, hints):
    """Count a dropped warp only if SF showed its neighbors consecutively."""
    index = {w.desired-SLOP:w for w in rows.values()}
    if len(index) != len(rows):
        raise ValueError('duplicate desired time')
    shown, skipped, long_pairs = {}, set(), set()
    for a, b in history(sf, index):
        left, right = index[a.desired].system, index[b.desired].system
        if left >= right:
            raise ValueError('reordered display records')
        if right-left > len(rows) or any(i not in rows for i in range(left+1, right)):
            continue  # Never infer a dropped warp from a missing log row.
        for i, f in ((left, a), (right, b)):
            w = rows[i]
            if f.ready < w.submit or shown.setdefault(i, f) != f:
                raise ValueError('inconsistent display history')
            if not w.status and (w.acquire > 0 and w.acquire != f.ready or
                                 0 < w.present < 2**62 and w.present != f.present):
                raise ValueError('native and SF fence conflict')
        skipped.update(range(left+1, right))
        if b.present-a.present > 1.5*SCAN:
            long_pairs.add((left, right))
    if skipped.intersection(shown):
        raise ValueError('conflicting dropped and displayed IDs')
    if not shown:
        raise ValueError('no complete display pairs')
    # A bound on one successful write requires an uninterrupted run of
    # accepted hints. Do not interpolate across a skipped or lost sample.
    peak = {}
    for a, b in zip(hints, hints[1:]):
        n = b.sent-a.sent
        if n == b.system-a.system and n <= 72:
            peak.update((i, b.peak) for i in range(a.system+1, b.system+1))

    def breakdown(ids):
        frames = [(w, e) for w, e, _ in timed if w.system in ids and w.ok and not w.status
                  and 0 < w.submit <= w.acquire < 2**62 and 0 < w.gpu <= w.done-w.submit]
        return dict(count=len(ids), measured=len(frames),
                    late=sum(w.acquire > e for w, e in frames),
                    late_gt_1_5ms=sum(w.acquire-e > 1500000 for w, e in frames),
                    pose_submit_gt_2ms=sum(w.submit-w.pose > 2000000 for w, _ in frames),
                    residual_gt_2ms=sum(w.acquire-w.submit-w.gpu > 2000000 for w, _ in frames),
                    hint_bracketed=sum(w.system in peak for w, _ in frames),
                    pose_submit_minus_peak_gt_2ms=sum(w.system in peak and
                        w.submit-w.pose-peak[w.system] > 2000000 for w, _ in frames),
                    pose_submit_ms=ms(w.submit-w.pose for w, _ in frames),
                    submit_budget_ms=ms(e-w.submit for w, e in frames),
                    gpu_ms=ms(w.gpu for w, _ in frames),
                    residual_ms=ms(w.acquire-w.submit-w.gpu for w, _ in frames),
                    acquire_margin_ms=ms(e-w.acquire for w, e in frames))

    return dict(long_intervals=len(long_pairs),
                long_with_skips=sum(b > a+1 for a, b in long_pairs),
                long_then_skip=sum(b == a+1 and b+1 in skipped for a, b in long_pairs),
                dropped=breakdown(skipped), shown=breakdown(shown))


def report(log, start_ns=None, end_ns=None, sf=None):
    marks = re.findall(r'\bDirectAHB window=(\d+),(\d+)', log)
    if len(marks) > 1:
        raise ValueError('use a single benchmark per log')
    lo, hi = map(int, marks[0]) if marks else (0, 2**63-1)
    lo = lo if start_ns is None else start_ns
    hi = hi if end_ns is None else end_ns
    groups, _, _ = read_log(log)
    clocks, _ = feedback(log)
    # Renderer IDs can repeat across sessions. Never join across a reset.
    if len(groups) != 1:
        raise ValueError('use one Monado surface and mode per log')
    _, mode, warps = groups[0]
    rows = {w.system: w for w in warps if lo <= w.pose <= hi and w.warp and w.layers and w.source > 0}
    if not rows:
        raise ValueError('no active warps in requested interval')
    timed = []
    for w in rows.values():
        c = clocks.get(w.desired)
        edge = target(c, w.submit)
        if edge is not None:
            timed.append((w, edge, c.period))
    acquired = [(w, e, p) for w, e, p in timed if w.ok and not w.status and 0 < w.submit <= w.acquire < 2**62]
    shown = [(w, e, p) for w, e, p in acquired if w.acquire <= w.present < 2**62]
    latched = [(w, e, p) for w, e, p in shown if w.submit <= w.latch <= w.present]
    late = [(w, e) for w, e, p in shown if w.present > e + p * 3 // 2]
    gpu = [(w, e) for w, e, _ in acquired if 0 < w.gpu <= w.done - w.submit]
    hints = sample_hints(log, rows)
    return dict(mode=mode, active=len(rows), timed=len(timed), acquired=len(acquired),
                presented=len(shown), latched=len(latched), valid_gpu=len(gpu),
                submit_late=sum(w.submit >= e for w, e, _ in timed),
                acquire_late=sum(w.acquire > e for w, e, _ in acquired),
                latch_before_acquire=sum(w.latch < w.acquire for w, _, _ in latched),
                presented_late=len(late), late_and_acquire_late=sum(w.acquire > e for w, e in late),
                submit_budget_ms=ms(e-w.submit for w, e, _ in timed),
                gpu_ms=ms(w.gpu for w, _ in gpu),
                submit_acquire_minus_gpu_ms=ms(w.acquire-w.submit-w.gpu for w, _ in gpu),
                acquire_margin_ms=ms(e-w.acquire for w, e, _ in acquired),
                edge_latch_ms=ms(w.latch-e for w, e, _ in latched),
                edge_present_ms=ms(w.present-e for w, e, _ in shown),
                pose_present_ms=ms(w.present-w.pose for w, _, _ in shown),
                display=display_gaps(sf, rows, timed, hints) if sf is not None else None,
                hints=coverage(hints, rows, {w.system:e for w, e, _ in timed}),
                io_error_lines=len(re.findall(r'\bPacificM deadline (?:open|write) errno=', log)))


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('log', type=Path)
    parser.add_argument('--start-ns', type=int)
    parser.add_argument('--end-ns', type=int)
    parser.add_argument('--sf', type=Path, help='SurfaceFlinger latency history')
    args = parser.parse_args()
    print(json.dumps(report(args.log.read_text(), args.start_ns, args.end_ns,
                            args.sf.read_text() if args.sf else None), indent=2))
