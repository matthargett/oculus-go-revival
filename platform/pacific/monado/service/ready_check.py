#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Check a disputed SF ready time against adjacent native display records."""
import argparse
import json
import re
from pathlib import Path
from audit import SLOP, SF, audit, feedback
from timing import read_log


def exclude_one(log, surface, window, system):
    """Return a view with a gap at one proven contradiction. Never bridge the gap."""
    groups = [rows for number, _, rows in read_log(log)[0] if number == window]
    if len(groups) != 1:
        raise ValueError("select one window and mode")
    native = {w.system: w for w in groups[0] if w.ok and w.layers and w.source > 0}
    triple = [native.get(system + i) for i in (-1, 0, 1)]
    if None in triple:
        raise ValueError("need three consecutive active frames")
    warp = triple[1]
    if any(w.status or not w.pose <= w.submit <= w.acquire <= w.latch <=
           w.first <= w.present < 2**62 for w in triple):
        raise ValueError("invalid native fence order")
    if not triple[0].present < warp.present < triple[2].present:
        raise ValueError("native presentations are not increasing")
    desired = warp.desired - SLOP
    # This test is intentionally narrower than matching desired and ready.
    if desired <= 0:
        raise ValueError("invalid desired time")
    if desired >= warp.submit:
        # Here an acquire after submission is plausible in principle.
        # Only flag a discrepancy when it would leave less time than
        # the measured warp, the native chain has sufficient time and
        # all three presentation timestamps have WSI corroboration.
        if not desired < warp.submit + warp.gpu <= warp.acquire:
            raise ValueError("desired time could be a valid acquire")
        _, wsi = feedback(log)
        if any(wsi.get(w.desired - SLOP) != {w.present} for w in triple):
            raise ValueError("require all three WSI presentations")
    lines = surface.splitlines()
    layer = None
    rows = {}
    suspects = []
    for i, line in enumerate(lines):
        if line.startswith("SURFACE "):
            m = re.fullmatch(r"SURFACE \S+ SurfaceView\[Monado\]\(BLAST\)#(\d+)\s*", line)
            layer = m[1] if m else None
            continue
        if not layer or not re.fullmatch(r"\d+\s+\d+\s+\d+\s*", line):
            continue
        event = SF(layer, *map(int, line.split()))
        rows[i] = event
        if event.desired == desired:
            suspects.append(i)
    if len(suspects) != 1:
        raise ValueError("expected exactly one observation of the disputed timestamp")
    i, = suspects
    event = rows[i]
    if event.present != warp.present or event.ready != desired:
        raise ValueError("expected identical presentation and desired repeated as ready")
    for offset, w in [(-1, triple[0]), (1, triple[2])]:
        if rows.get(i + offset) != SF(event.layer, w.desired - SLOP, w.present, w.acquire):
            raise ValueError("need exact neighboring observations in one poll")
    # Leave a non-frame line so history() resets its previous row. Do not
    # substitute the native acquire or turn two real periods into one miss.
    lines[i] = ""
    evidence = dict(window=window, system=system, line=i+1, layer=event.layer,
                    sf_ready_and_desired_ns=desired, submit_ns=warp.submit,
                    native_acquire_ns=warp.acquire, present_ns=warp.present,
                    before_ns=warp.present - triple[0].present,
                    after_ns=triple[2].present - warp.present)
    if desired >= warp.submit:
        evidence.update(post_submit=True, gpu_ns=warp.gpu, wsi_presentations=3)
    return "\n".join(lines), evidence


if __name__ == "__main__":
    cli = argparse.ArgumentParser(description=__doc__)
    cli.add_argument("log", type=Path)
    cli.add_argument("surface", type=Path)
    cli.add_argument("--window", required=True, type=int)
    cli.add_argument("--system", required=True, type=int)
    cli.add_argument("--start-ns", required=True, type=int)
    cli.add_argument("--end-ns", required=True, type=int)
    args = cli.parse_args()
    log = args.log.read_text(errors="replace")
    surface, proof = exclude_one(log, args.surface.read_text(), args.window, args.system)
    if not args.start_ns <= proof["submit_ns"] < proof["present_ns"] <= args.end_ns:
        cli.error("disputed presentation outside selected interval")
    result, = (r for r in audit(log, surface, 0, args.start_ns, args.end_ns)
               if r["window"] == args.window)
    print(json.dumps({"excluded": proof, "covered": result}, indent=2))
