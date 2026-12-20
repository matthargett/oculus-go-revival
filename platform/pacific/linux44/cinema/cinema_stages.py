#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""Match Pacific Cinema latch markers to guarded SF rows and display commits."""
import argparse
import csv
import json
import re
from pathlib import Path
from statistics import median
from cinema_intervals import guard


def parse(layer, trace):
    header = re.search(r'entries-in-buffer/entries-written: (\d+)/(\d+)', trace)
    if not header or header[1] != header[2]:
        raise ValueError("bad or overwritten trace")
    events = 0
    display = []
    jobs = []
    retired = {}
    submits = {}
    job = None
    for line in trace.splitlines():
        hit = re.search(r'(\d+)\.(\d{6,9}): (.*)$', line)
        if not hit:
            continue
        events += 1
        ns = int(hit[1])*1000000000+int(hit[2].ljust(9, "0"))
        detail = hit[3]
        request = re.fullmatch(r'tracing_mark_write: I\|(\d+)\|presentIn ([-.0-9]+) ms', detail)
        if request:
            job = dict(predicted=ns+round(float(request[2])*1000000),
                       surfaceflinger=request[1], commands=[])
            continue
        if job and detail.startswith('tracing_mark_write: I|'+job['surfaceflinger']+
                                     '|latchBuffer '+layer+' - '):
            if 'latch_ns' in job:
                raise ValueError("multiple latches for one request")
            job.update(latch_ns=ns)
            jobs.append(job)
        if detail.startswith('mdp_commit: num=0 '):
            display.append(ns)
        command = re.match(r'adreno_cmdbatch_(queued|retired): ctx=(\d+) .*?\bts=(\d+) ', detail)
        if not command or not int(command[3]):
            continue
        key = int(command[2]), int(command[3])
        if command[1] == 'queued' and 'RenderEngine-' in line and job:
            if key in submits:
                raise ValueError("repeated RenderEngine timestamp")
            submits[key] = ns
            job["commands"].append(key)
        elif command[1] == 'retired' and key in submits:
            if key in retired:
                raise ValueError("repeated retirement")
            retired[key] = ns
    if events != int(header[1]):
        raise ValueError("incomplete trace")
    return jobs, submits, retired, display


def correlate(log, timeline, trace):
    report, rows = guard(log, timeline)
    jobs, submits, retired, display = parse(report["layer"], trace)
    hits = 0
    for job in jobs:
        rows_near = [r for r in rows if r.get('desired_ns') and
                     abs(r['desired_ns']-job['predicted']) < 1000000]
        if len(rows_near) != 1 or "reject" in rows_near[0]:
            continue
        row = rows_near[0]
        p, d, latch = row['present_ns'], row['desired_ns'], job['latch_ns']
        commits = [ns for ns in display if abs(ns-p) < 2000000]
        if len(commits) != 1 or not p-row["since_release_ns"] < latch <= min(p, commits[0]):
            continue
        if 'latch_ns' in row:
            raise ValueError("ambiguous latch")
        hits += 1
        row.update(latch_ns=latch, commit_ns=commits[0],
                   latch_minus_target_ns=latch-d, present_minus_latch_ns=p-latch,
                   request_residual_ns=job['predicted']-d, commit_residual_ns=commits[0]-p)
        if len(job['commands']) == 1:
            key = job['commands'][0]
            if key in retired and latch < submits[key] < retired[key] <= p:
                row.update(gpu_context=key[0], gpu_timestamp=key[1],
                           latch_to_submit_ns=submits[key]-latch,
                           submit_to_retire_ns=retired[key]-submits[key],
                           retire_to_present_ns=p-retired[key])
    if not hits:
        raise ValueError("no matched latches")
    stages = ["latch_minus_target_ns", "present_minus_latch_ns",
              "latch_to_submit_ns", "submit_to_retire_ns", "retire_to_present_ns"]
    long_pairs = []
    pairs = 0
    for previous, row in zip(rows, rows[1:]):
        if 'previous_gap_ns' not in row or 'latch_ns' not in previous or 'latch_ns' not in row:
            continue
        pairs += 1
        for key in stages:
            if key in row and key in previous:
                row['change_'+key] = row[key]-previous[key]
        if row['previous_gap_ns'] > 50000000:
            long_pairs.append(row["frame"])
    summary = {}
    for key in stages:
        values = [r[key] for r in rows if key in r]
        if values:
            summary[key] = median(values)
    report.update(traced_latches=len(jobs), matched_latches=hits,
                  matched_gpu_commands=sum("gpu_context" in r for r in rows),
                  adjacent_latch_pairs=pairs, traced_long_pairs_ending_at=long_pairs,
                  median_stages=summary)
    return report, rows


if __name__ == "__main__":
    cli = argparse.ArgumentParser(description=__doc__)
    cli.add_argument("log", type=Path)
    cli.add_argument("timeline", type=Path)
    cli.add_argument("trace", type=Path)
    cli.add_argument("--csv", type=Path)
    args = cli.parse_args()
    report, rows = correlate(args.log.read_text(errors="replace"), args.timeline.read_text(),
                             args.trace.read_text(errors="replace"))
    if args.csv:
        with args.csv.open("x", newline="") as stream:
            fields = list(dict.fromkeys(k for row in rows for k in row))
            writer = csv.DictWriter(stream, fieldnames=fields)
            writer.writeheader()
            writer.writerows(rows)
    print(json.dumps(report, indent=2))
