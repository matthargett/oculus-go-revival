#!/usr/bin/env python3
# SPDX-License-Identifier: BSD-3-Clause
"""Attribute gaps without submitted KGSL work to stages inside Dawn wire calls."""
import argparse
from collections import defaultdict
import json
from pathlib import Path
import re
from statistics import mean

from fence_report import BATCH, CLOCK, report
from flow import RETIRE

CALL = 'WebGPUDecoderImpl::HandleDawnCommands'


def summarize(us):
    ordered = sorted(us)
    return dict(total=round(sum(us)/1000, 3), mean=round(mean(us)/1000, 3),
                p50=round(ordered[(len(us)-1)//2]/1000, 3),
                p95=round(ordered[int((len(us)-1)*0.95)]/1000, 3))


def batches(lines, window, tid):
    """Validate every batch, skipping dependency-only work."""
    start, end = window
    records = defaultdict(dict)
    for line in lines:
        if 'LOST ' in line or line.startswith('unavailable kgsl/adreno_cmdbatch'):
            raise ValueError('Incomplete KGSL trace')
        m = BATCH.search(line)
        if not m or m[5] == '0' or m[3] not in ('queued', 'submitted', 'retired'):
            continue
        row = records[m[4], m[5]]
        stage = m[3]
        if stage in row:
            raise ValueError('Repeated KGSL context and sequence')
        row[stage] = round(float(m[2])*1e6)
        if stage == 'queued':
            row['owner'] = m[1]
            row['ctx'] = int(m[4])
            row['mine'] = bool(re.search(rf'\bCrGpuMain-{tid}\s', line))
        if stage == 'retired':
            stamp = CLOCK.search(line)
            if stamp and int(stamp[2]) > int(stamp[1]):
                row['ticks'] = int(stamp[2])-int(stamp[1])
            detail = RETIRE.search(line)
            if detail:
                row['priority'], row['start'], row['stop'], row['ring'] = map(int, detail.groups())
    for row in records.values():
        if row.get('retired', end) < start or row.get('submitted', row.get('queued', start)) >= end:
            continue
        if 'submitted' not in row or 'retired' not in row:
            raise ValueError('KGSL trace must bracket token window', row)
        a, b = row['submitted'], row['retired']
        if b < a or row.get('queued', a) > a:
            raise ValueError('Unordered KGSL batch')
        yield row


def kgsl(lines, window, tid):
    active, work = [], []
    start, end = window
    for row in batches(lines, window, tid):
        active.append((row['submitted'], row['retired']))
        if row.get('mine') and start <= row['queued'] < end:
            work.append(row)
    merged = []
    for a, b in sorted(active):
        if merged and a <= merged[-1][1]:
            merged[-1][1] = max(b, merged[-1][1])
        else:
            merged.append([a, b])
    return merged, sorted(work, key=lambda x: x['queued'])


def gpu_thread(events):
    tids = {e['tid'] for e in events
            if e['name'] == 'thread_name' and e['args']['name'] == 'CrGpuMain'}
    if len(tids) != 1:
        raise ValueError('Need one CrGpuMain thread')
    return tids.pop()


def wire_calls(events, work, window, tid):
    last = window[0]
    calls = [e for e in events if e['name'] == CALL and e['tid'] == tid and 'dur' in e and
             window[0] <= e['ts'] <= e['ts']+e['dur'] <= window[1]]
    for e in sorted(calls, key=lambda x: x['ts']):
        begin, end = e['ts'], e['ts']+e['dur']
        if begin < last:
            raise ValueError('Overlapping Dawn calls')
        last = end
        jobs = [r for r in work if begin <= r['queued'] < end]
        yield e, jobs


def analyze(events, lines, window):
    tid = gpu_thread(events)
    active, work = kgsl(lines, window, tid)

    def uncovered(a, b):
        return b-a-sum(max(0, min(y, b)-max(x, a)) for x, y in active)

    groups = defaultdict(lambda: defaultdict(list))
    joined = 0
    calls = list(wire_calls(events, work, window, tid))
    for e, jobs in calls:
        begin, end = e['ts'], e['ts']+e['dur']
        joined += len(jobs)
        group = groups[e['args']['bytes'], len(jobs)]
        group['wall'].append(end-begin)
        group['no_submitted'].append(uncovered(begin, end))
        if 'tdur' in e:
            group['cpu'].append(e['tdur'])
        previous = begin
        for i, job in enumerate(jobs):
            queued = job['queued']
            gap = queued-previous
            group[f'before_{i}_wall'].append(gap)
            group[f'before_{i}_no_submitted'].append(uncovered(previous, queued))
            if 'tdur' in e:
                # Assign every off-CPU microsecond in the call to this gap.
                group[f'before_{i}_cpu_lower_bound'].append(max(0, gap-e['dur']+e['tdur']))
            if 'ticks' in job:
                group[f'batch_{i}_elapsed'].append(job['ticks']/19.2)
            previous = queued
        if jobs:
            group['tail_no_submitted'].append(uncovered(previous, end))
    if not joined:
        raise ValueError('No Dawn calls with KGSL queues, check trace categories and clocks')
    out = []
    for (size, count), g in sorted(groups.items()):
        n = len(g['wall'])
        out.append(dict(wire_bytes=size, queues=count, calls=n,
                        ms={k: summarize(v) for k, v in g.items() if len(v) == n}))
    return dict(queued=len(work), joined=joined, calls=len(calls), groups=out)


if __name__ == '__main__':
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument('chrome', type=Path)
    ap.add_argument('kernel', type=Path)
    args = ap.parse_args()
    events = [json.loads(line) for line in args.chrome.read_text().splitlines()]
    lines = args.kernel.read_text().splitlines()
    result = report(events, lines)
    result['dawn'] = analyze(events, lines, result['window_us'])
    print(json.dumps(result, indent=2))
