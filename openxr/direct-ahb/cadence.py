# SPDX-License-Identifier: GPL-3.0-only
"""Join one readback-free DirectAHB trial to its actual presentation history."""
import argparse
from collections import Counter
from decimal import Decimal
import json
from pathlib import Path
import sys

from verify import log_report, require

sys.path.insert(0, str(Path(__file__).resolve().parents[2] /
                       "platform/pacific/monado/service"))
from audit import audit
from timing import read_log, stats


def clock_window(text, start, end):
    """Rows are uptime in seconds, GPU Hz, max_pwrlevel, thermal_pwrlevel."""
    samples = []
    prev = -1
    for line in text.splitlines():
        ts, hz, cap, thermal = line.split()
        t = int(Decimal(ts) * 1_000_000_000)
        require(t > prev, "non-monotonic clock capture")
        prev = t
        if start <= t <= end:
            require(int(hz) > 0, "invalid GPU clock")
            samples.append((t, int(hz), int(cap), int(thermal)))
    require(samples, "no matching GPU samples")
    times = [start] + [s[0] for s in samples] + [end]
    gap = max(b - a for a, b in zip(times, times[1:]))
    clocks = Counter(s[1] for s in samples)
    capped = sum(bool(cap or thermal) for _, _, cap, thermal in samples)
    return dict(hz_counts=dict(clocks), max_gap_ms=round(gap / 1e6, 3),
                limited_samples=capped,
                single_uncapped_hz=(samples[0][1] if len(clocks) == 1 and
                                    gap <= 1_000_000_000 and not capped else None))


def report(mode, log, sf, clock):
    client = log_report(log, mode, 0)
    start, end = client["start_ns"], client["end_ns"]
    windows = list(audit(log, sf, 0, start, end, True))
    require(len(windows) == 1, "need exactly one presentation window")
    display = windows[0]
    require(display["span_s"] >= .8 * ((end - start) / 1e9),
            "insufficient presentation coverage")
    groups, _, _ = read_log(log)
    warps = [w for _, _, rows in groups for w in rows
             if w.layers and w.source and w.ok and start <= w.pose <= end]
    require(len(warps) == display["rows"], "ambiguous warp history")
    require(all(w.gpu > 0 for w in warps), "incomplete GPU timing")
    return dict(client=client, display=display, warp_gpu_ms=stats(w.gpu for w in warps),
                clock=clock_window(clock, start, end))


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("producer", choices=["gl", "vk"])
    for name in ("log", "surfaceflinger", "clocks"):
        parser.add_argument(name, type=Path)
    parser.add_argument("--require-hz", type=int)
    args = parser.parse_args()
    result = report(args.producer, args.log.read_text(errors="replace"),
                    args.surfaceflinger.read_text(errors="replace"), args.clocks.read_text())
    print(json.dumps(result, indent=2))
    if args.require_hz is not None and args.require_hz != result["clock"]["single_uncapped_hz"]:
        parser.error("clock samples do not establish the requested operating point")
