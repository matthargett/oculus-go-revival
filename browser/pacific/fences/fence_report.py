#!/usr/bin/env python3
# SPDX-License-Identifier: BSD-3-Clause
"""Join a single Chromium XR trace with monotonic KGSL events on Pacific."""

import argparse
from collections import defaultdict
import json
import re

BATCH = re.compile(r'(\S+)-\d+ .*? (\d+\.\d+): adreno_cmdbatch_(\w+): ctx=(\d+) .*?ts=(\d+) ')
FENCE = re.compile(r' (\d+\.\d+): syncpoint_fence(_expire)?: ctx=(\d+) fence=(.*)$')
CLOCK = re.compile(r'start=(\d+) retire=(\d+)')


def quantiles(values):
    seq = sorted(values)
    if not seq:
        raise ValueError('Missing trace samples')
    return [round(seq[int((len(seq)-1)*p)], 3) for p in (0.5, 0.95, 1)]


def joined_fences(deps, sync, group, begin):
    """Only join unique names and a single sync-only batch followed by its payload."""
    traces = sorted(sync + [(r['queued'], None, r) for r in group],
                    key=lambda item: item[0])
    pairs = []
    ambiguous = 0
    for i, (q, label, row) in enumerate(traces):
        if not row or i < 2 or label or 'submitted' not in row:
            continue
        # Per-context order must be registration, ts=0, then nonzero ts.
        start, name, _ = traces[i-2]
        if start < begin or not start < traces[i-1][0] < q:
            continue
        if not name or not name.startswith('MergeFD ') or traces[i-1][1] != '':
            continue
        events = deps[name]
        if len(events) != 2 or events[0] != (start, False) or not events[1][1]:
            ambiguous += 1
            continue
        expiry, _ = events[1]
        submit = row['submitted']
        if expiry < start or submit < max(expiry, q):
            continue
        outstanding = max(0, expiry - q)
        pairs.append((expiry-start, outstanding, submit-q-outstanding))
    if not pairs:
        return {}
    return dict(merged_fences=len(pairs), ambiguous=ambiguous,
                pending_at_queue=sum(x[1] > 0 for x in pairs),
                registered_to_expiry_ms=quantiles(x[0]/1000 for x in pairs),
                queued_pending_ms=quantiles(x[1]/1000 for x in pairs),
                after_dependency_ms=quantiles(x[2]/1000 for x in pairs))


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
    sync = defaultdict(list)
    deps = defaultdict(lambda: defaultdict(list))
    for line in lines:
        if 'LOST ' in line or line.startswith('unavailable kgsl/adreno_cmdbatch'):
            raise ValueError('Incomplete KGSL trace')
        fence = FENCE.search(line)
        if fence:
            timestamp, expire, context, label = fence.groups()
            time = round(float(timestamp)*1e6)
            deps[context][label].append((time, bool(expire)))
            if not expire:
                sync[context].append((time, label or 'unlabelled', None))
        match = BATCH.search(line)
        if not match:
            continue
        task, timestamp, stage, context, seq = match.groups()
        if seq == '0' and stage == 'queued':
            sync[context].append((round(float(timestamp)*1e6), '', None))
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
        record.update(joined_fences(deps[context], sync[context], group, begin))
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
