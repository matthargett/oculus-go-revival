# SPDX-License-Identifier: GPL-3.0-only
"""Group CPU zero-fill events by Prism warp and scene publication intervals.

Requires the matching AArch64 driver and bionic build IDs in the report.
Times are CLOCK_MONOTONIC. Counts exclude incomplete edge intervals.
"""
import argparse
from bisect import bisect_left
from collections import Counter
import json
from math import ceil
from pathlib import Path
import re
from statistics import median

PC = 'libc.so+53008'
LR = 'vulkan.msm8996.so+11dddc'


def groups(events, ranges):
    events = sorted(events)
    if not events:
        return {'events': 0, 'intervals': 0}
    counts = Counter()
    spans = []
    previous = -1
    for start, end in ranges:
        if previous > start or start >= end:
            raise ValueError('overlap or inverted times')
        previous = end
        if not events[0] < start < end < events[-1]:
            continue
        a = bisect_left(events, start)
        b = bisect_left(events, end)
        counts[b-a] += 1
        if b-a > 1:
            spans.append(events[b-1]-events[a])
    spans.sort()
    result = dict(events=len(events), intervals=sum(counts.values()), faults_per_interval=dict(counts))
    if spans:
        values = median(spans), spans[ceil(.95 * len(spans))-1], spans[-1]
        result['first_last_ms'] = [round(x * 1e-6, 3) for x in values]
    return result


def rows(counters, log, pc=PC, lr=LR):
    start = 'PMU begin app=vulkan '
    stop = 'PMU end app=vulkan '
    if counters.count(start) != 1 or counters.count(stop) != 1:
        raise ValueError('need one complete Vulkan sample')
    block = counters.split(start)[1].split(stop)[0]
    tasks = {}
    faults = []
    rings = 0
    app_events = 0
    for line in block.splitlines():
        fields = dict(re.findall(r'(\w+)=([^ ]+)',line))
        if line.startswith('PMU task target=vulkan '):
            tasks[fields['tid']] = fields['comm']
        if line.startswith('PMU rings '):
            if any(int(fields[k]) for k in ('lost','skipped','bad','throttle')):
                raise ValueError('incomplete fault stream')
            rings += 1
        if line.startswith('PMU fault ') and 'pc' in fields:
            app_events += 1
            if fields['pc']==pc and fields.get('lr')==lr and fields.get('major')=='0':
                faults.append((int(fields['ns']),fields['tid']))
    if rings != 1 or not app_events:
        raise ValueError('missing attributed perf sample')
    by_name = {'Thread-2': [], 'PrismWarp': []}
    for ns, tid in faults:
        name = tasks.get(tid)
        if name not in by_name:
            raise ValueError('unattributed driver task')
        by_name[name].append(ns)

    # Begin and swap enclose one warp. Consecutive distinct published
    # timestamps enclose the next scene recording on the client thread.
    frames = []
    published = []
    prior_id = prior_pair = None
    for line in log.split('Prism eye=')[-1].splitlines():
        if not line.startswith('PacificXR XR_HISTORY row '):
            continue
        row = [int(s) for s in line.split()[3:]]
        if len(row)!=18:
            raise ValueError('truncated frame')
        frame_id, pair, pub, begin, sample, swap = row[:6]
        if prior_id is not None:
            if frame_id <= prior_id or pair < prior_pair:
                raise ValueError('reordered frame history')
            if pair==prior_pair and pub!=published[-1][1]:
                raise ValueError('changed publication')
        if pair!=prior_pair:
            published.append((pair,pub))
        if not begin <= sample <= swap:
            raise ValueError('invalid late pose sample')
        frames.append((begin,swap))
        prior_id,prior_pair = frame_id,pair
    if len(published)<2:
        raise ValueError('no frame history')
    scene = [(ta,tb) for (a,ta),(b,tb) in zip(published,published[1:]) if b==a+1]
    return dict(attributed_events=app_events, site_events=len(faults),
                warp=groups(by_name['PrismWarp'],frames),
                scene=groups(by_name['Thread-2'],scene))


if __name__=='__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('counters',type=Path)
    parser.add_argument('log',type=Path)
    parser.add_argument('--pc',default=PC)
    parser.add_argument('--lr',default=LR)
    args = parser.parse_args()
    print(json.dumps(rows(args.counters.read_text(),args.log.read_text(),args.pc,args.lr), indent=2))
