#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""Only compare physically possible, adjacent direct Cinema requests."""
import argparse
import csv
import json
import re
from collections import Counter
from pathlib import Path
from cinema_timeline import N, PANEL_NS, groups, one


def guard(log, text):
    origin = int(one(r"^PacificCinema movie first open_ns=(\d+) ", log))
    one(r"^PacificCinema CODEC_COMPLETE direct .*exact_callbacks=true", log)
    samples = {}
    previous = -1
    last_target = -1
    for line in re.findall(r"^PacificCinema movie sample (.*)$", log, re.M):
        fields = dict(re.findall(r"(\w+)=(-?\d+|n/a)", line))
        k, pts, out, release, target, returned = (
            int(fields.get(key, "-1")) for key in
            ("frame", "pts_us", "output_us", "release_us", "target_us", "returned_us"))
        if not previous < k < N or abs(pts*30-k*1000000) >= 30:
            raise ValueError("unexpected sample order or PTS")
        if not 0 <= out <= release <= returned or target <= last_target:
            raise ValueError("unexpected release or target order")
        samples[target] = k, origin+1000*release, out
        previous = k
        last_target = target
    if not samples:
        raise ValueError("no frame_samples rows")

    layer, shown = groups(text)
    counts = Counter((d-origin)//1000 for _, requests in shown for d in requests)
    if len(counts.keys()-samples.keys()) > N-len(samples):
        raise ValueError("more unmatched targets than missing samples")
    rows = []
    ticks = Counter()
    gaps = []
    prior = None
    last = -1
    for p, requests in shown:
        row = dict(present_ns=p)
        rows.append(row)
        if len(requests) != 1:
            row["reject"] = "shared_present"
        else:
            d = next(iter(requests))
            row["desired_ns"] = d
            t = (d-origin)//1000
            if counts[t] != 1:
                row["reject"] = "reused_target"
            elif t not in samples:
                row["reject"] = "no_sample"
            else:
                k, release, out = samples[t]
                if k <= last:
                    raise ValueError("reordered SF target")
                last = k
                row.update(frame=k, since_release_ns=p-release, output_us=out,
                           present_minus_target_ns=p-d, release_lead_ns=d-release)
                # The log truncates to us. Require at least one whole us.
                if p < release + 1000:
                    row["reject"] = "before_release" if p < release else "uncertain_release"
        if "reject" in row:
            prior = None
            continue
        if prior is not None and prior["frame"]+1 == row["frame"]:
            gap = p-prior["present_ns"]
            steps = round(gap/PANEL_NS)
            if steps < 1:
                raise ValueError("shorter than half a panel period")
            row.update(previous_gap_ns=gap, panel_ticks=steps,
                       output_gap_us=row["output_us"]-prior["output_us"],
                       target_gap_ns=row["desired_ns"]-prior["desired_ns"],
                       delay_change_ns=row["present_minus_target_ns"]-
                       prior["present_minus_target_ns"])
            ticks[steps] += 1
            gaps.append(gap)
        prior = row
    if not gaps:
        raise ValueError("no adjacent, physically possible pair")
    report = dict(layer=layer, samples=len(samples), distinct_presents=len(shown),
                  rejected=dict(Counter(r['reject'] for r in rows if 'reject' in r)),
                  verified_pairs=len(gaps), excluded_pairs=N-1-len(gaps),
                  ticks=dict(sorted(ticks.items())),
                  max_verified_gap_us=max(gaps)//1000,
                  long_intervals_ending_at=[r["frame"] for r in rows
                                            if r.get("previous_gap_ns", 0) > 50000000])
    return report, rows


if __name__ == "__main__":
    cli = argparse.ArgumentParser(description=__doc__)
    cli.add_argument("log", type=Path)
    cli.add_argument("timeline", type=Path)
    cli.add_argument("--csv", type=Path)
    args = cli.parse_args()
    report, rows = guard(args.log.read_text(errors="replace"), args.timeline.read_text())
    if args.csv:
        with args.csv.open("x", newline="") as stream:
            fields = list(dict.fromkeys(k for row in rows for k in row))
            writer = csv.DictWriter(stream, fieldnames=fields)
            writer.writeheader()
            writer.writerows(rows)
    print(json.dumps(report, indent=2))
