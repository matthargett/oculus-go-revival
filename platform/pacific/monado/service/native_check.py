#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Cross-check one complete Pacific native presentation history, independent of SF polling."""
import argparse
import json
from pathlib import Path

from audit import feedback, history, SLOP
from timing import read_log, stats, SCAN


def check(log, window, start_ns=None, end_ns=None, seconds=None, surface=None, exclude_system=None):
    groups = [group for group in read_log(log)[0] if group[0] == window]
    if len(groups) != 1:
        raise ValueError("select one window and mode")
    _, mode, rows = groups[0]
    active = [w for w in rows if w.ok and w.layers and w.source > 0]
    if not active:
        raise ValueError("no active frames")
    if seconds is not None:
        if start_ns is not None or end_ns is not None or seconds <= 0:
            raise ValueError("choose a positive duration or both cutoffs")
        # Same endpoint as webgpu_minute.py. Ignore repeated poses of
        # the last source while the browser is closing the session.
        end_ns = next(w.pose for w in active if w.source == active[-1].source)
        start_ns = end_ns - seconds * 10**9
    if start_ns is None or end_ns is None or not active[0].pose <= start_ns < end_ns <= active[-1].pose:
        raise ValueError("incomplete source window")
    selected = [w for w in rows if start_ns <= w.pose <= end_ns]
    if len(selected) < 2:
        raise ValueError("insufficient frames")
    # Do not hide a missing ID at a cutoff between the retained rows.
    for a, b in zip(rows, rows[1:]):
        if a.pose < end_ns and b.pose > start_ns and b.system != a.system + 1:
            raise ValueError(f"missing warp after {a.system}")

    _, wsi = feedback(log)
    displayed, missing_wsi = [], []
    for w in selected:
        if not (w.ok and w.layers > 0 and w.warp and w.source > 0 and w.status == 0 and
                0 < w.pose <= w.submit <= w.queued <= w.done < 2**62 and
                w.submit <= w.acquire < 2**62 and w.desired > SLOP):
            raise ValueError(f"invalid warp or acquire at {w.system}")
        stamp = wsi.get(w.desired - SLOP)
        # -2 is the native invalid timestamp. Pending, partially missing
        # and failed queries cannot prove that a warp went unpresented.
        if (w.latch, w.first, w.present) == (-2, -2, -2):
            if stamp:
                raise ValueError(f"WSI on missing presentation at {w.system}")
            continue
        if not w.acquire <= w.latch <= w.first <= w.present < 2**62:
            raise ValueError(f"invalid native fence order at {w.system}")
        if stamp is None:
            missing_wsi.append(w.system)
        elif stamp != {w.present}:
            raise ValueError(f"conflicting WSI presentation at {w.system}")
        displayed.append(w)
    if not displayed or displayed[0] != selected[0] or displayed[-1] != selected[-1]:
        raise ValueError("need both presentation endpoints")
    if any(a.number >= b.number or a.desired >= b.desired or a.target >= b.target or a.source > b.source
           for a, b in zip(selected, selected[1:])):
        raise ValueError("non-increasing warp timestamps or frame numbers")
    pairs = list(zip(displayed, displayed[1:]))
    if any(a.present >= b.present for a, b in pairs):
        raise ValueError("non-increasing native presentation")
    span = displayed[-1].present - displayed[0].present
    changes = sum(a.source != b.source for a, b in pairs)
    gaps = []
    for a, b in pairs:
        missed = round((b.present-a.present)/SCAN)-1
        if missed > 0:
            gaps.append((a.system,b.system,missed))
    result = dict(window=window, mode=mode, start_ns=start_ns, end_ns=end_ns,
                  rows=len(selected), tracked=sum(bool(w.tracked) for w in selected),
                  presented=len(displayed), paired=len(pairs), span_ns=span,
                  hz=round(len(pairs)*1e9/span, 5), changes=changes, source_hz=round(changes*1e9/span, 5),
                  missing_scans=sum(n for _, _, n in gaps), long_intervals=len(gaps),
                  unpresented_warps=len(selected)-len(displayed),
                  skipped_render_slots=sum(max(0, round((b.target-a.target)/SCAN)-1)
                                           for a, b in zip(selected, selected[1:])),
                  pose_present_ms=stats(w.present-w.pose for w in displayed),
                  intervals_ms=stats(b.present-a.present for a, b in pairs),
                  wsi_exact=len(displayed)-len(missing_wsi), missing_wsi=missing_wsi)

    if exclude_system is not None:
        from ready_check import exclude_one
        if surface is None or exclude_system not in {w.system for w in displayed}:
            raise ValueError("need the disputed display and surface history")
        surface, proof = exclude_one(log, surface, window, exclude_system)
        if not start_ns <= proof["submit_ns"] < proof["present_ns"] <= end_ns:
            raise ValueError("disputed presentation outside selected interval")
        result["sf_exclusion"] = proof
    if surface is not None:
        index = {w.desired-SLOP: w for w in selected}
        native_pairs = {(a.system, b.system) for a, b in pairs}
        covered, layers = set(), set()
        for left, right in history(surface, index):
            layers.add(left.layer)
            for row in (left, right):
                w = index[row.desired]
                if row.present != w.present or row.ready != w.acquire:
                    raise ValueError(f"conflicting SF history at {w.system}")
            key = index[left.desired].system, index[right.desired].system
            if key not in native_pairs:
                raise ValueError("SF skipped a native presentation within a poll")
            covered.add(key)
        if len(layers) != 1 or not covered:
            raise ValueError("expected one matching SF layer")
        extra = [(a, b, n) for a, b, n in gaps if (a, b) not in covered]
        result.update(sf_pairs=len(covered), native_only_pairs=len(pairs)-len(covered),
                      native_only_gaps=extra, native_only_missed_scans=sum(n for _, _, n in extra))
    return result


if __name__ == "__main__":
    cli = argparse.ArgumentParser(description=__doc__)
    cli.add_argument("log", type=Path)
    cli.add_argument("--window", type=int, required=True)
    cli.add_argument("--start-ns", type=int)
    cli.add_argument("--end-ns", type=int)
    cli.add_argument("--seconds", type=int, help="end at first occurrence of the last active source")
    cli.add_argument("--surface", type=Path, help="also compare adjacent SF observations")
    cli.add_argument("--exclude-system", type=int, help="require ready_check proof for one SF exclusion")
    a = cli.parse_args()
    print(json.dumps(check(a.log.read_text(errors="replace"), a.window, a.start_ns, a.end_ns, a.seconds,
                           a.surface.read_text() if a.surface else None, a.exclude_system), indent=2))
