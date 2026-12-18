#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""Recompute all latency statistics from one completed shell-UID trial."""
import argparse
from pathlib import Path
import re


def values(pattern, line):
    found = re.fullmatch(pattern, line)
    if not found:
        raise ValueError("missing or malformed timing record")
    return [int(x) for x in found.groups()]


def parse(text):
    if text.splitlines()[-1:] != ["finished exit=0 signal=0"]:
        raise ValueError("missing clean shell exit")
    rows = [x for x in text.splitlines() if x.startswith(("latency ", "PASS ", "finished "))]
    if (len(rows) != 70 or rows[-2:] !=
            ["PASS software stereo timing","finished exit=0 signal=0"]):
        raise ValueError("incomplete or repeated trial")
    mode, capacity = values(r"latency rate=48000 channels=2 requestedMode=1 actualMode=(\d+) capacity=(\d+)", rows[0])
    written, captured, underruns, poll = values(
        r"latency written=(\d+) captured=(\d+) underruns=(\d+) longestPollUs=(\d+)",rows[1])
    if not 396000 <= written < 396240 or captured > 480000 or mode not in (0,1,2):
        raise ValueError("incomplete signal or unexpected format")
    results = []
    for run in (0,1):
        delays, depths, shifts = [], [], []
        for i in range(32):
            marker, shift, depth, delay = values(
                r"latency marker=(\d+) offset=(-?\d+) queue=(-?\d+) delayUs=(\d+)", rows[2+33*run+i])
            destination = run * 192000 + 24000 + i*4800 + shift
            if (marker != run*32+i or delay <= 0 or depth < 0 or
                not 0 <= destination <= captured-127):
                raise ValueError("marker bounds or ordering")
            delays.append(delay)
            depths.append(depth)
            shifts.append(shift)
        slips = [abs(a-b) for a,b in zip(shifts,shifts[1:])]
        data = values(
            r"latency profile=(\d+) buffer=(\d+) n=32 p50Us=(\d+) p95Us=(\d+) maxUs=(\d+) "
            r"queueP50Frames=(\d+) underruns=(\d+) gaps=(\d+) maxSlipFrames=(\d+)",rows[34+33*run])
        delays.sort()
        depths.sort()
        if (data[0]!=run or not 0<data[1]<=capacity or data[6]>underruns or
            data[2:6] != [delays[15],delays[30],delays[-1],depths[15]] or
            data[7:] != [sum(bool(x) for x in slips),max(slips)]):
            raise ValueError("reported statistics do not match marker observations")
        results.append(data)
    if sum(row[6] for row in results)>underruns:
        raise ValueError("more profile underruns than total")
    return mode, capacity, underruns, poll, results


if __name__ == "__main__":
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument("log",type=Path)
    try:
        mode, capacity, total, poll, rows = parse(p.parse_args().log.read_text(errors="replace"))
    except ValueError as err:
        raise SystemExit(str(err))
    print(f"Software only. Mode {mode}, capacity {capacity} frames, {total} underruns, longest poll {poll/1000:.3f} ms")
    for run, buf, p50, p95, high, queue, underruns, gaps, slip in rows:
        print(f"Window {run}, {buf} frames, n=32, p50/p95/max {p50/1000:.3f}/{p95/1000:.3f}/{high/1000:.3f} ms, "
              f"median queue {queue} frames, {underruns} underruns, {gaps} gaps, largest slip {slip} frames")
