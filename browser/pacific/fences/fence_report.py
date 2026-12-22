#!/usr/bin/env python3
# SPDX-License-Identifier: BSD-3-Clause
"""Join a single Chromium XR trace with monotonic KGSL events on Pacific."""

import argparse
from collections import defaultdict
import json
import re

BATCH = re.compile(r'(\S+)-\d+ .*? (\d+\.\d+): adreno_cmdbatch_(\w+): ctx=(\d+) .*?ts=(\d+) ')
CLOCK = re.compile(r'start=(\d+) retire=(\d+)')


def quantiles(values):
    seq = sorted(values)
    if not seq:
        raise ValueError('Missing trace samples')
    return [round(seq[int((len(seq)-1)*p)], 3) for p in (0.5, 0.95, 1)]


def report(events, lines):
    by_name = defaultdict(list)
    for event in events:
        by_name[event['name']].append(event)
    pending = {}
    spans = []
    for event in sorted(by_name['OpenXrRenderLoop::WaitSyncToken'], key=lambda e: e['ts']):
        key = (event['pid'], event['id2']['local'])
        if event['ph'] == 'b':
            if key in pending:
                raise ValueError('Ambiguous overlapping token')
            pending[key] = event['ts']
        elif event['ph'] == 'e' and key in pending:
            spans.append((pending.pop(key), event['ts']))
    if not spans:
        raise ValueError('No completed XR tokens')
    begin, end = spans[0][0], spans[-1][1]
    if end <= begin:
        raise ValueError('Invalid clock range')
    summary = {'completed_tokens': len(spans), 'window_us': [begin, end],
               'token_ms': quantiles((b-a)/1000 for a,b in spans)}
    for name in ('requestAnimationFrame', 'xrWaitFrame', 'OpenXrRenderLoop::WaitOnFence', 'WebGPU'):
        calls = [e for e in by_name[name] if 'dur' in e]
        if calls:
            summary[name] = {'n': len(calls), 'wall_ms': quantiles(e['dur']/1000 for e in calls)}
            if all('tdur' in e for e in calls):
                summary[name]['thread_ms'] = round(sum(e['tdur'] for e in calls)/1000, 3)

    rows = defaultdict(dict)
    owners = {}
    ticks = defaultdict(list)
    for line in lines:
        if 'LOST ' in line or line.startswith('unavailable kgsl/adreno_cmdbatch'):
            raise ValueError('Incomplete KGSL trace')
        match = BATCH.search(line)
        if not match:
            continue
        task, timestamp, stage, context, seq = match.groups()
        if seq == '0':
            continue  # sync-only batches don't retire as submitted work
        time = round(float(timestamp)*1e6)
        if stage == 'queued':
            owners[context] = task
        rows[context, seq][stage] = time
        if stage == 'retired' and begin <= time <= end:
            stamp = CLOCK.search(line)
            if stamp:
                start, stop = map(int, stamp.groups())
                if stop < start:
                    raise ValueError('Non-monotonic GPU ticks')
                ticks[context].append((stop-start)/19200)
    contexts = []
    for context, task in owners.items():
        group = [r for (ctx, _), r in rows.items()
                 if ctx == context and begin <= r.get('queued', -1) <= end]
        if not group:
            continue
        complete = [(r['queued'], r['submitted'], r['retired']) for r in group
                    if 'submitted' in r and 'retired' in r]
        if not complete:
            continue
        record = {'id': context, 'thread': task, 'queued': len(group),
                  'complete': len(complete),
                  'before_submit_ms': quantiles((s-q)/1000 for q,s,r in complete),
                  'submit_to_retire_ms': quantiles((r-s)/1000 for q,s,r in complete)}
        if ticks[context]:
            # Hardware intervals grouped by retirement within the window,
            # independently of the cohort grouped by queue time above.
            record['gpu_retired'] = len(ticks[context])
            record['gpu_ms_per_token'] = round(sum(ticks[context])/len(spans), 3)
        contexts.append(record)
    if not contexts:
        raise ValueError('No overlapping KGSL batches. Check trace clock and session.')
    summary['contexts'] = contexts
    return summary


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('chrome', type=argparse.FileType('r'))
    parser.add_argument('kernel', type=argparse.FileType('r'))
    args = parser.parse_args()
    print(json.dumps(report(map(json.loads, args.chrome), args.kernel), indent=2))
