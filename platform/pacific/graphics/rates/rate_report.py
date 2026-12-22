#!/usr/bin/env python3
# SPDX-License-Identifier: Apache-2.0
"""Summarize callbacks without inferring rate from a requested Android mode."""
from collections import Counter
from itertools import groupby
import json
from pathlib import Path
import re
from statistics import median


def events(text):
    block = re.findall(r"^MDSS BEGIN (\d+)\n(.*?)^MDSS END (\d+)$", text, re.M | re.S)
    if len(block) != 1 or text.count("MDSS BEGIN") != 1 or text.count("MDSS END") != 1:
        raise ValueError("expected one MDSS capture")
    start, data, total = block[0]
    values = []
    for line in data.splitlines():
        match = re.fullmatch(r"MDSS (\d+) (\d+) (\d+)", line)
        if not match:
            raise ValueError("malformed MDSS callback")
        t, read, rate = map(int, match.groups())
        if not int(start) <= t <= read or (values and t <= values[-1][0]):
            raise ValueError("stale or reordered MDSS callback")
        values.append((t, read, rate))
    if int(total) != len(values):
        raise ValueError("truncated MDSS capture")
    return values


def period_summary(records):
    intervals = [b[0] - a[0] for a,b in zip(records, records[1:])]
    # Only direct, one-period spacings. Leave multiples, switches and
    # scheduling gaps unclassified, since polling drops coalesced events.
    def closest(dt):
        for hz in [60, 72]:
            if abs(dt * hz - 1e9) <= .05e9:
                return hz
        return 0
    steps = [closest(dt) for dt in intervals]
    runs = [(hz, len(list(group))) for hz,group in groupby(steps)]
    states = [(rate, len(list(group))) for rate,group in groupby(records, key=lambda item: item[2])]
    return {
        "mdssCallbacks": len(records),
        "elapsedNs": sum(intervals),
        "medianIntervalNs": median(intervals) if intervals else None,
        "medianReadDelayNs": median(read-t for t,read,_ in records) if records else None,
        "intervalsWithin5PctByHz": dict(Counter(steps)),
        "longestDirectRun": {hz: max([n for rate,n in runs if hz==rate], default=0) for hz in [60,72]},
        "dynamicFpsRuns": states,
    }


def summarize(text):
    records = events(text)
    result = period_summary(records)
    # A polling window may include activity launch and idle callbacks.
    # Use actual SF presentation timestamps, never the Android refresh vote.
    if "SF_BEGIN" not in text:
        return result
    windows = re.findall(r"^LAYER=([^\n]+)\nSF_BEGIN\n(.*?)^SF_END$", text, re.M | re.S)
    names = {name for name, _ in windows}
    if len(windows) != text.count("SF_BEGIN") or len(names) != 1 or not re.fullmatch(
            r"SurfaceView\[org\.(gorevival\.xr14\.(shared|cap)|khronos\.openxr\.hello_xr\.(vulkan|opengles))"
            r"[^\]]*\]\(BLAST\)#\d+", next(iter(names))):
        raise ValueError("expected complete histories for one probe SurfaceView")
    stamps = set()
    for _, raw in windows:
        for line in raw.strip().splitlines()[1:]:
            desired, present, ready = map(int, line.split())
            if 0 < desired <= present < 2**62 and 0 < ready < 2**62:
                stamps.add(present)
    if not stamps:
        raise ValueError("no complete SF timestamps")
    start, end = min(stamps), max(stamps)
    result.update(
        surfaceWindowNs=[start,end],
        callbacksInside=period_summary([row for row in records if start <= row[0] <= end]),
        callbacksAfter=period_summary([row for row in records if row[0] > end]),
    )
    return result


if __name__ == "__main__":
    import argparse
    ap = argparse.ArgumentParser()
    ap.add_argument("timeline", type=Path)
    try:
        print(json.dumps(summarize(ap.parse_args().timeline.read_text()), indent=2))
    except ValueError as exc:
        ap.error(str(exc))
