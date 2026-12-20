#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""Join direct Cinema's diagnostic sample rows to focused SurfaceFlinger presents."""
import argparse
import csv
import json
import re
from collections import Counter
from pathlib import Path

N = 180
PANEL_NS = 13_903_800


def one(pattern, text):
    matches = re.findall(pattern, text, re.M)
    if len(matches) != 1:
        raise ValueError("expected one " + pattern)
    return matches[0]


def samples(log):
    origin = int(one(r"^PacificCinema movie first open_ns=(\d+) ", log))
    one(r"^PacificCinema CODEC_COMPLETE direct .*exact_callbacks=true", log)
    rows = []
    for line in re.findall(r"^PacificCinema movie sample (.*)$", log, re.M):
        fields = dict(re.findall(r"(\w+)=(-?\d+|n/a)", line))
        row = {k: None if v == 'n/a' else int(v) for k, v in fields.items()}
        required = ["frame", "pts_us", "output_us", "release_us", "target_us",
                    "returned_us", "rendered_us", "callback_us"]
        if any(row.get(k) is None for k in required):
            raise ValueError("missing frame timing")
        if row['frame'] != len(rows) or abs(row['pts_us']*30 - 1000000*len(rows)) >= 30:
            raise ValueError("unexpected frame order or PTS")
        if row['release_us'] < row['output_us'] or row['returned_us'] < row['release_us']:
            raise ValueError("unexpected release order")
        if rows and row["target_us"] <= rows[-1]["target_us"]:
            raise ValueError("nonincreasing target")
        rows.append(row)
    if len(rows) != N:
        raise ValueError("need all 180 frame_samples rows")
    return origin, rows


def groups(text):
    layer = one(r"^LAYER=(.*)$", text).strip()
    if not re.fullmatch(r"SurfaceView\[org\.gorevival\.cinema14/[^\s\]]+\]\(BLAST\)#\d+", layer):
        raise ValueError("expected one direct movie layer")
    blocks = re.findall(r"^SF_BEGIN\n(.*?)^SF_END$", text, re.M | re.S)
    if not blocks or len(blocks) != text.count("SF_BEGIN") or len(blocks) != text.count("SF_END"):
        raise ValueError("incomplete SF trace")
    shown, prior = {}, set()
    for block in blocks:
        lines = block.splitlines()
        if not lines or not lines[0].isdigit() or abs(int(lines[0])-PANEL_NS) > 100000:
            raise ValueError("expected 72 Hz panel")
        current = set()
        for line in lines[1:]:
            if not re.fullmatch(r"\d+\s+\d+\s+\d+\s*", line):
                continue
            desired, present, ready = map(int, line.split())
            # A present can precede the requested time slightly.
            if not 0 < present < 2**62 or not 0 < desired < 2**62:
                continue
            by_target = shown.setdefault(present, {})
            if by_target.setdefault(desired, ready) != ready:
                raise ValueError("conflicting readiness timestamp")
            current.add(present)
        if not current:
            continue
        if prior and not prior.intersection(current):
            raise ValueError("lost presentation coverage")
        prior = current
    if not shown:
        raise ValueError("no layer timestamps")
    return layer, sorted(shown.items())


def presentations(text):
    layer, timestamps = groups(text)
    if any(len(entries) != 1 for _, entries in timestamps):
        raise ValueError("shared present time, use --layer-only for intervals")
    return layer, [(p, *next(iter(entries.items()))) for p, entries in timestamps]


def intervals(text):
    # Consecutive distinct layer timestamps remain observable even when
    # codec logs are missing or several buffers share one present fence.
    layer, timestamps = groups(text)
    prior = None
    rows = []
    ticks = Counter()
    for p, entries in timestamps:
        row = dict(present_ns=p, requests=len(entries),
                   desired_ns=next(iter(entries)) if len(entries) == 1 else None)
        if prior is not None:
            gap = p-prior
            steps = round(gap/PANEL_NS)
            if steps < 1:
                raise ValueError("shorter than half a panel period")
            row.update(previous_gap_ns=gap, panel_ticks=steps)
            ticks[steps] += 1
        rows.append(row)
        prior = p
    gaps = [r["previous_gap_ns"] for r in rows[1:]]
    report = dict(layer=layer, distinct_presents=len(rows),
                  shared_presents=sum(r["requests"] > 1 for r in rows),
                  ticks=dict(sorted(ticks.items())),
                  max_layer_gap_us=max(gaps, default=0)//1000,
                  gaps_gt50ms=sum(g > 50000000 for g in gaps))
    return report, rows


def join(log, timeline):
    origin, frames = samples(log)
    layer, observed = presentations(timeline)
    targets = {r["target_us"]: r for r in frames}
    previous = None
    skips = 0
    ticks = Counter()
    first = None
    gaps = []
    for p,d,a in observed:
        # FrameReport reports time relative to the open epoch, truncated to us.
        row = targets.get((d-origin)//1000)
        if row is None:
            raise ValueError("layer timestamp does not match an exact target bin")
        row.update(desired_ns=d, present_ns=p, ready_ns=a, present_minus_target_ns=p-d)
        if previous is not None:
            jump = row['frame']-previous['frame']
            if jump <= 0:
                raise ValueError("duplicate or reordered target")
            skips += jump-1
            gap = p-previous['present_ns']
            steps = round(gap/PANEL_NS)
            if steps < 1:
                raise ValueError("shorter than half a panel period")
            row.update(previous_gap_ns=gap, target_gap_ns=d-previous['desired_ns'],
                       skipped_between=jump-1, panel_ticks=steps)
            ticks[steps] += 1
            if gap > 50000000:
                gaps.append(row["frame"])
        else:
            first = row["frame"]
        previous = row
    report = dict(layer=layer, frames=N, matched=len(observed), first=first,
                  last=previous['frame'], unseen_inside=skips, ticks=dict(sorted(ticks.items())),
                  max_layer_gap_us=max((r.get("previous_gap_ns",0) for r in frames))//1000,
                  long_intervals_ending_at=gaps,
                  first_target_gap_us=frames[1]["target_us"]-frames[0]["target_us"],
                  max_target_gap_us=max(b['target_us']-a['target_us'] for a,b in zip(frames,frames[1:])),
                  reused_target_as_ready=sum(d==a for p,d,a in observed))
    return report, frames


if __name__ == "__main__":
    cli = argparse.ArgumentParser(description=__doc__)
    cli.add_argument("log", type=Path)
    cli.add_argument("timeline", type=Path)
    cli.add_argument("--csv", type=Path)
    cli.add_argument("--layer-only", action="store_true",
                     help="report layer intervals only, without assigning frame IDs")
    args = cli.parse_args()
    text = args.timeline.read_text()
    if args.layer_only:
        report, frames = intervals(text)
    else:
        report, frames = join(args.log.read_text(errors='replace'), text)
    if args.csv:
        with args.csv.open('x', newline='') as stream:
            fields = list(dict.fromkeys(k for f in frames for k in f))
            writer = csv.DictWriter(stream, fieldnames=fields)
            writer.writeheader()
            writer.writerows(frames)
    print(json.dumps(report, indent=2))
