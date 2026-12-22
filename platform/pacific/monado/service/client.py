#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Join PacificM client batches to server frame IDs by bracketing both IPC calls."""
from collections import defaultdict, namedtuple
from pathlib import Path
from statistics import mean
import argparse
import json
import re

from timing import app_events, read_log, stats

Call = namedtuple("Call", "api start end cpu_start cpu_end")
Chain = namedtuple("Chain", "pid tid width height arrays faces samples mip format usage images")


def parse_calls(text):
    streams, chains = defaultdict(list), []
    for line in text.splitlines():
        match = re.search(r'\bPacificM ([RC]) (.*)', line)
        if not match:
            continue
        if match[1] == 'C':
            fields = list(map(int, match[2].split()))
            if len(fields) == 6:  # Existing compositor clock feedback.
                continue
            if len(fields) != len(Chain._fields):
                raise ValueError('invalid PacificM C record')
            chains.append(Chain(*fields)._asdict())
            continue
        pid, tid, *calls = match[2].split()
        stream = streams[int(pid), int(tid)]
        for raw in calls:
            api, *times = raw.split(',')
            c = Call(api, *map(int, times))
            if min(c.start, c.cpu_start) < 0 or c.end < c.start or c.cpu_end < c.cpu_start:
                raise ValueError('invalid client clock')
            if stream and (c.start < stream[-1].end or c.cpu_start < stream[-1].cpu_end):
                raise ValueError('client calls are not serialized on their thread')
            stream.append(c)
    if not streams:
        raise ValueError('no PacificM client calls')
    return streams, chains


def batches(calls):
    # Only report complete begin..end spans from one thread. A wait
    # is allowed to run on another thread. No nearest-time matching.
    current = []
    for c in calls:
        if c.api == 'B':
            current = [c]
        elif current:
            current.append(c)
            if c.api == 'E':
                yield current
                current = []


def sample(times):
    return dict(n=len(times), mean=round(mean(times) / 1e6, 3), p50_p95_max=stats(times))


def analyze(streams, server, lo, hi):
    series = defaultdict(list)
    matched = set()
    frames = [p for p in server if lo <= p.begin and p.delivered <= hi]
    for stream in streams.values():
        for c in stream:
            if lo <= c.start and c.end <= hi:
                series[c.api + '_wall'].append(c.end - c.start)
                series[c.api + '_cpu'].append(c.cpu_end - c.cpu_start)
        for batch in batches(stream):
            b, e = batch[0], batch[-1]
            linked = [p for p in frames if b.start <= p.begin <= b.end
                      and e.start <= p.delivered <= e.end]
            if len(linked) != 1:
                continue
            if linked[0] in matched:
                raise ValueError('ambiguous client/server join')
            matched.add(linked[0])
            wall = sum(c.end-c.start for c in batch)
            cpu = sum(c.cpu_end-c.cpu_start for c in batch)
            series['span_wall'].append(e.end-b.start)
            series['calls_wall'].append(wall)
            series['calls_cpu'].append(cpu)
            series['outside_wall'].append(e.end-b.start-wall)
            series['outside_cpu'].append(e.cpu_end-b.cpu_start-cpu)
            for left, right in zip(batch, batch[1:]):
                key = f'gap_{left.api}_{right.api}'
                series[key + '_wall'].append(right.start-left.end)
                series[key + '_cpu'].append(right.cpu_start-left.cpu_end)
    return dict(server=len(frames), matched=len(matched),
                ms={k: sample(v) for k, v in sorted(series.items())})


def report(text, seconds):
    if seconds <= 0:
        raise ValueError('require positive interval')
    streams, chains = parse_calls(text)
    groups, _, _ = read_log(text)
    server, _ = app_events(text)
    windows = []
    for number, mode, rows in groups:
        active = [w for w in rows if w.layers and w.source]
        if not active:
            continue
        end = next(w.pose for w in active if w.source == active[-1].source)
        start = max(active[0].pose, end - int(seconds*1e9))
        windows.append(dict(window=number, mode=mode, start=start, end=end,
                            **analyze(streams, server, start, end)))
    return dict(chains=chains, windows=windows)


if __name__ == '__main__':
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument('log', type=Path)
    ap.add_argument('--seconds', type=float, default=10)
    args = ap.parse_args()
    print(json.dumps(report(args.log.read_text(errors='replace'), args.seconds), indent=2))
