#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Audit adjacent SurfaceFlinger display fences from one Pacific Monado guest boot."""
import argparse
from collections import Counter, defaultdict, namedtuple
import json
from pathlib import Path
import re

from timing import read_log, app_events, stats, SCAN

SF = namedtuple('SF', 'layer desired present ready')
Clock = namedtuple('Clock', 'desired wake anchor period adjustment source')
SLOP = 500000


def history(text, desired=None):
    """Only count pairs observed together within a single named BLAST poll."""
    pairs = set()
    layer = previous = None
    for line in text.splitlines():
        if line.startswith('SURFACE '):
            m = re.fullmatch(r'SURFACE \S+ SurfaceView\[Monado\]\(BLAST\)#(\d+)\s*', line)
            layer = m[1] if m else None
            previous = None
            continue
        if not layer or not re.fullmatch(r'\d+\s+\d+\s+\d+\s*', line):
            previous = None
            continue
        frame = SF(layer, *map(int, line.split()))
        if desired is not None and frame.desired not in desired:
            previous = None
            continue
        if not (0 < frame.ready <= frame.present < 2**62 and frame.desired > 0):
            previous = None
            continue
        if previous:
            if frame.present <= previous.present:
                raise ValueError('non-increasing display time within one poll')
            pairs.add((previous, frame))
        previous = frame
    return sorted(pairs, key=lambda pair: pair[0].present)


def feedback(log):
    clocks = {}
    wsi = defaultdict(set)
    for line in log.splitlines():
        m = re.search(r'\bPacificM ([CG]) (.*)', line)
        if not m:
            continue
        fields = list(map(int, m[2].split()))
        if m[1] == 'C':
            if len(fields) == 11:  # Optional client swapchain metadata.
                continue
            if len(fields) != len(Clock._fields):
                raise ValueError('invalid PacificM C record')
            c = Clock(*fields)
            if c.desired in clocks:
                raise ValueError('duplicate prediction')
            clocks[c.desired] = c
        else:
            desired, present = fields
            wsi[desired].add(present)
    return clocks, wsi


def audit(log, sf, trim_ms=3000, start_ns=0, end_ns=2**63-1, bins=False):
    groups, _, _ = read_log(log)
    _, offsets = app_events(log)
    clocks, wsi = feedback(log)
    for number, mode, rows in groups:
        active = [w for w in rows if w.layers and w.source > 0 and w.ok]
        if not active:
            continue
        start = max(start_ns, active[0].pose + trim_ms * 1000000)
        active = [w for w in active if start <= w.pose <= end_ns]
        if not active:
            continue
        index = {w.desired-SLOP:w for w in active}
        if len(index) != len(active):
            raise ValueError('duplicate desired timestamp')
        included = []
        seen = {}
        ids = {w.system:w for w in active}
        phase = defaultdict(lambda: [0, 0])
        # Validate only the requested time range. An invalid timestamp
        # during teardown still fails a full-window audit.
        for left, right in history(sf, index):
            a = index.get(left.desired)
            b = index.get(right.desired)
            if not a or not b:
                continue
            if b.system <= a.system or right.layer != left.layer:
                raise ValueError('reordered SF history')
            # A lost log row is not evidence that SF skipped a render.
            if any(i not in ids for i in range(a.system+1, b.system)):
                continue
            for w, s in ((a, left), (b, right)):
                if s.ready < w.submit or s.present < w.pose:
                    raise ValueError('invalid acquisition time')
                if seen.setdefault(w.system, s) != s:
                    raise ValueError('ambiguous SF match')
            included.append((a, b, left, right))
            for i in range(a.system+1, b.system+1):
                slot = ((right.present - ids[i].pose) % SCAN) // 1000000
                phase[slot][0] += 1
                phase[slot][1] += i != b.system
        n = len(included)
        if not n:
            continue
        span = sum(r.present-l.present for a,b,l,r in included)/1e9
        missed = sum(max(0, round((r.present-l.present)/SCAN)-1) for a,b,l,r in included)
        changes = sum(a.source != b.source for a,b,l,r in included)
        unlatched = sum(b.system-a.system-1 for a,b,l,r in included)
        # Measure skipped rendering slots separately from unpresented
        # submissions. Neither count is a partition of missing scans.
        observed = {i for a,b,l,r in included for i in range(a.system+1, b.system+1)}
        late = sum(max(0, round((ids[i].target - ids[i-1].target)/SCAN)-1) for i in observed)
        feedback_rows = [clocks[w.desired] for w in active if w.desired in clocks]
        display = [(ids[i], s) for i, s in seen.items()]
        result = dict(window=number, mode=mode, rows=len(active), presented=len(seen), paired=n,
                      span_s=round(span, 4), hz=round(n/span, 2), source_hz=round(changes/span, 2),
                      changes=changes, missing_scans=missed, unpresented_warps=unlatched,
                      skipped_render_slots=late,
                      tracked_rewarps=sum(a.source==b.source and b.warp and b.tracked for a,b,l,r in included),
                      interval_ms=stats(r.present-l.present for a,b,l,r in included),
                      pose_present_ms=stats(s.present-w.pose for w,s in display),
                      pose_ready_ms=stats(s.ready-w.pose for w,s in display),
                      ready_present_ms=stats(s.present-s.ready for w,s in display),
                      raw_error_ms=stats(s.present-w.target for w,s in display),
                      error_ms=stats(s.present-w.target-offsets.get(w.pose, 0) for w,s in display),
                      native_exact=sum(w.status==0 and w.present==s.present for w,s in display),
                      native_conflicts=sum(w.status==0 and 0 < w.present < 2**62 and w.present!=s.present
                                           for w,s in display),
                      wsi_exact=sum(wsi.get(s.desired)=={s.present} for w,s in display),
                      wsi_conflicts=sum(s.desired in wsi and wsi[s.desired]!={s.present} for w,s in display),
                      clocks=dict(Counter(c.source for c in feedback_rows)),
                      estimate_ms=stats(c.period for c in feedback_rows if c.source))
        if bins:
            result['phase_ms'] = dict(sorted(phase.items()))
        yield result


if __name__ == '__main__':
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument('log', type=Path)
    p.add_argument('sf', type=Path)
    p.add_argument('--trim-ms', type=int, default=3000)
    p.add_argument('--start-ns', type=int, default=0)
    p.add_argument('--end-ns', type=int, default=2**63-1)
    p.add_argument('--phase-bins', action='store_true')
    opt = p.parse_args()
    for item in audit(opt.log.read_text(errors='replace'), opt.sf.read_text(), opt.trim_ms,
                      opt.start_ns, opt.end_ns, opt.phase_bins):
        print(json.dumps(item))
