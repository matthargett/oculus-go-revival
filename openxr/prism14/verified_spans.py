#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""Report contiguous, exact matches when the strict full-window join fails."""
import argparse
from collections import Counter
import json
from pathlib import Path
import re

from history import SCAN, intervals, read_history, join
from deadlines import report, stream_info, trace_data, trace_stats


def verified_spans(log, timeline, trace=None, streamed=False, hz=19200000):
    frames = read_history(log)
    windows = intervals(timeline)
    layers = set(re.findall(r'^(?:LAYER=)?(org\.gorevival\.xr14\.[^\s]+PrismSurface#\d+)$', timeline, re.M))
    if len(layers) != 1:
        raise ValueError('expected one layer')
    layer = layers.pop()
    data = trace_data(trace, layer, streamed) if trace is not None else None
    lookup = {}
    for f in frames:
        if f.status == 0 and f.ready > 0:
            if f.ready in lookup:
                raise ValueError('ambiguous acquire fence')
            lookup[f.ready] = f
    reasons = Counter()
    spans = []
    start, previous = 0, 0
    for i, (p,d,r) in enumerate(windows):
        f = lookup.get(r)
        if f and f.present in (-2,-1,0,p) and f.latch > 0:
            if f.id <= previous:
                raise ValueError('reordered matching frames')
            previous = f.id
            continue
        reasons['no_exact_acquire' if not f else 'missing_latch_or_present_conflict'] += 1
        if d == r:
            reasons['of_which_desired_equals_ready'] += 1
        spans.append((start,i))
        start = i+1
    spans.append((start,len(windows)))
    out = []
    whole = {}
    for start, end in spans:
        if end-start < 2:
            reasons['isolated'] += end-start
            continue
        records = windows[start:end]
        block = '\n'.join(f'{d} {p} {r}' for p,d,r in records)
        focus = f'LAYER={layer}\nSF_BEGIN\n{block}\nSF_END'
        result = report(log, focus)
        result['first_layer_row'] = start
        result['end_layer_row_exclusive'] = end
        if data:
            _, matched = join(log, focus)
            if any(f.id in data[1] for _,_,f in matched):
                # Keep whole-trace counter and GPU statistics out of the spans.
                stats = trace_stats(data, matched, frames, hz)
                # GPU matching uses all worker posts and does not require the
                # corresponding layer row. Preserve one copy for this run.
                whole['whole_trace_gpu'] = stats.pop('gpu')
                for k in ('commits','mdp_commits','present_markers','commit_gap_ms','dispatch_gap_ms',
                          'sf_scheduler_events'):
                    stats.pop(k)
                result['trace'] = stats
        out.append(result)
    if not out:
        raise ValueError('no consecutive verified presentations')
    slots = sum(max(0,round((b[0]-a[0])/SCAN)-1) for a,b in zip(windows,windows[1:]))
    return dict(layer_rows=len(windows), full_layer_missing_slots=slots,
                verified_rows=sum(r['matched'] for r in out), excluded=dict(reasons),
                verified_missing_slots=sum(r['missing_slots'] for r in out), spans=out, **whole)


if __name__ == '__main__':
    cli = argparse.ArgumentParser(description=__doc__)
    cli.add_argument('log', type=Path)
    cli.add_argument('timeline', type=Path)
    cli.add_argument('--trace', type=Path)
    cli.add_argument('--trace-log', type=Path)
    args = cli.parse_args()
    streamed = False
    if args.trace_log:
        ix = re.fullmatch(r'trace(\d+)', args.trace.name) if args.trace else None
        if not ix:
            cli.error('--trace-log requires --trace ending in traceN')
        streamed = stream_info(args.trace_log.read_text(),int(ix[1]),args.trace.stat().st_size)
    print(json.dumps(verified_spans(args.log.read_text(errors='replace'),args.timeline.read_text(),
                                    args.trace.read_text(errors='replace') if args.trace else None,
                                    streamed), indent=2))
