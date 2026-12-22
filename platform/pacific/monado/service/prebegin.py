#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Audit speculative Monado command starts after previous GPU retirement."""
import argparse
from collections import namedtuple
import json
from pathlib import Path
import re

from audit import feedback
from deadline import ms
from stages import stages, STAGES
from timing import read_log


Start = namedtuple('Start', 'system start wall cpu minor major success consumed')


def report(log, allow_partial=False):
    groups, _, _ = read_log(log)
    windows = re.findall(r'\bDirectAHB window=(\d+),(\d+)', log)
    if len(groups) != 1 or len(windows) > 1:
        raise ValueError('use one mode and window')
    lo, hi = map(int, windows[0]) if windows else (0, 2**63-1)
    raw = stages(log)
    samples = {}
    for line in re.findall(r'\bPacificM B ([^\n]*)', log):
        values = list(map(int, line.split()))
        if len(values) != 8 or min(values) < 0 or max(values[-2:]) > 1:
            raise ValueError('invalid pre-begin counters')
        s = Start(*values)
        if s.system in samples or (not s.start and any(values[2:7])):
            raise ValueError('duplicate or impossible pre-begin record')
        samples[s.system] = s
    rows = [w for w in groups[0][2] if w.ok and w.warp and w.layers and w.source > 0 and lo <= w.pose <= hi]
    if not rows:
        raise ValueError('no active frames')
    all_warps = {w.system:w for w in groups[0][2]}
    trials, consumed, fallback = [], [], []
    missing = {}
    for w in rows:
        s = samples.get(w.system)
        z = raw.get(w.pose)
        if z and (z.system != w.system or sum(z.wall[:8]) != w.submit-w.pose or
                  sum(z.wall[8:]) != w.queued-w.submit):
            raise ValueError('invalid stage companion')
        if s and s.start and s.start < w.done:
            raise ValueError('recording before previous GPU retirement')
        reasons = []
        if not z:
            reasons.append('Z')
        if not s:
            reasons.append('B')
        elif s.consumed:
            prev = samples.get(w.system-1)
            warp = all_warps.get(w.system-1)
            if prev and (not prev.success or prev.start+prev.wall > w.pose or
                         warp and prev.start < warp.done):
                raise ValueError('consumption without completed recording')
            if not prev or not warp:
                reasons.append('previous')
        if reasons:
            if not allow_partial:
                raise ValueError(f'incomplete trace join for {w.system}')
            missing[w.system] = reasons
            continue
        if s.start:
            trials.append(s)
        (consumed if s.consumed else fallback).append(z)
    if not (consumed or fallback):
        raise ValueError('no complete pre-begin records')

    clocks, _ = feedback(log)
    overruns, slack = [], []
    for s in trials:
        w = all_warps[s.system]
        c = clocks.get(w.desired)
        if not c or not c.source or not 13600000 <= c.period <= 14200000:
            continue
        remaining = c.wake + c.period - s.start - s.wall
        slack.append(remaining)
        if remaining < 0:
            overruns.append(dict(system=s.system, late_ns=-remaining, elapsed_ns=s.wall, cpu_ns=s.cpu))

    def stats(records):
        return dict(count=len(records), begin_ms=ms(z.wall[STAGES.index('begin')] for z in records),
                    pose_to_submit_ms=ms(sum(z.wall[:8]) for z in records),
                    minor=sum(z.minor for z in records), major=sum(z.major for z in records))
    return dict(active=len(rows), measured=len(consumed)+len(fallback), missing=missing,
                phased=len(slack), estimated_slack_ms=ms(slack), overruns=overruns,
                attempted=len(trials), failures=sum(not x.success for x in trials),
                prepare_ms=ms(x.wall for x in trials), prepare_cpu_ms=ms(x.cpu for x in trials),
                prepare_minor=sum(x.minor for x in trials), prepare_major=sum(x.major for x in trials),
                consumed=stats(consumed), fallback=stats(fallback))


if __name__ == '__main__':
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument('log', type=Path)
    p.add_argument('--allow-partial', action='store_true',
                   help='list incomplete trace joins separately and exclude them from timing results')
    args = p.parse_args()
    print(json.dumps(report(args.log.read_text(errors='replace'), args.allow_partial), indent=2))
