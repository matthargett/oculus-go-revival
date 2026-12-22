#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Bound the OpenXR stages inside a measured JavaScript request-to-callback gap."""
import argparse
import json
from pathlib import Path
from statistics import mean
import sys

from client import parse_calls
sys.path.insert(0, str(Path(__file__).resolve().parents[4] / "browser/pacific/samples"))
from profile_queue import analyze, read


def frames(calls):
    starts = [i for i, call in enumerate(calls) if call.api == 'W'] + [len(calls)]
    for a, b in zip(starts, starts[1:]):
        batch = calls[a:b]
        names = ''.join(c.api for c in batch)
        # Keep the index of a malformed cycle. Never match across a dropped frame.
        if names.replace('P', '') != 'WBAIVSLLRE':
            yield None
            continue
        yield tuple(t / 1e6 for t in (batch[0].start, batch[names.rindex('L')].end,
                                      batch[names.index('R')].start, batch[names.index('E')].end))


def candidates(rows, streams):
    for thread, calls in streams.items():
        seq = list(frames(calls))
        for offset in range(len(seq)-len(rows)+1):
            matches = seq[offset:offset+len(rows)]
            if None in matches:
                continue
            # Offset adds to performance.now(). Locate must have completed
            # before the callback. Promise creation happens inside it, before
            # the browser ends this texture's access and releases the image.
            low = max(f[1]-r[2] for f, r in zip(matches, rows))
            high = min(f[2]-r[5] for f, r in zip(matches, rows))
            yield thread, offset, matches, low, high


def split(request, entry, previous, following, low, high, slack):
    _, _, release, end = previous
    wait, locate, _, _ = following
    # Release, end, wait and locate are ordered before callback entry.
    # A delayed JS slot may make the next request later than any of them.
    a, b = request+low-slack, request+high+slack
    span = entry-request
    edges = (release, end, wait, locate)

    def cuts(x):
        return [max(0, t-max(s, x)) for s, t in zip(edges, edges[1:])]

    def tail(d, bound):
        return max(0, min(span+2*d, entry+bound+d-locate))

    first, last = cuts(b), cuts(a)
    return dict(request_to_release=[max(0, release-b), max(0, release-a)],
                release_to_end=[first[0], last[0]], end_to_wait=[first[1], last[1]],
                wait_to_locate=[first[2], last[2]], locate_to_entry=[tail(-slack, low), tail(slack, high)],
                outside_release_to_locate=[max(0, span-2*slack-sum(last)), span+2*slack-sum(first)])


def report(rows, depth, streams, slack=.2):
    if not 0 <= slack <= 1:
        raise ValueError('Expected timestamp error bound between 0 and 1 ms')
    js = analyze(rows, depth=depth)['complete_intervals_ms']['js_request_to_callback']
    match = None
    nearest = None
    for thread, offset, seq, a, b in candidates(rows, streams):
        if a-slack > b+slack:
            nearest = a-b if nearest is None else min(nearest, a-b)
            continue
        if match is not None:
            raise ValueError('Ambiguous JS and client frame alignment')
        match = thread, offset, seq, a-slack, b+slack
    if not match:
        raise ValueError('No contiguous matching OpenXR sequence')
    thread, offset, seq, lo, hi = match
    parts = {i: split(*rows[i][1:3], seq[i-1], seq[i], lo, hi, slack)
             for i in range(depth, len(rows))}
    worst = max(parts, key=lambda i: rows[i][2]-rows[i][1])
    ranges = {k: [round(mean(p[k][j] for p in parts.values()), 4) for j in (0, 1)]
              for k in parts[worst]}
    return dict(thread=thread, first_wait_index=offset, matched=len(seq), timestamp_error_ms=slack,
                offset_ms=[round(lo, 6), round(hi, 6)], rejected_gap_ms=nearest,
                request_to_callback_ms=js, mean_bounds_ms=ranges,
                longest=dict(frame=rows[worst][0], ms=rows[worst][2]-rows[worst][1],
                             bounds_ms=parts[worst]))


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('cdp', type=Path)
    parser.add_argument('runtime', type=Path)
    parser.add_argument('--precision-ms', type=float, default=.2)
    opt = parser.parse_args()
    rows, depth, _ = read(opt.cdp.read_text())
    streams, _ = parse_calls(opt.runtime.read_text(errors='replace'))
    print(json.dumps(report(rows, depth, streams, opt.precision_ms), indent=2))
