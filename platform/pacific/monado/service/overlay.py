#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Client-side overlap signatures in the pinned Go WebGPU startup capture."""
import argparse
import json
from pathlib import Path
import re

from client import batches, parse_calls

# A single Android log, in log delivery order. Use a separate file per boot.
CHECK = re.compile(r'chromium\s+\[FATAL:[^\]]*xr_gpu_swap_chain\.cc:177\]'
                   r' Check failed: content_image_data\.shared_image\.')
EVENT = re.compile(r'\bPacificM ([CR]) (.*)')


def calls(lines, key):
    if not lines:
        return []
    try:
        streams, _ = parse_calls('\n'.join(lines))
    except (ValueError, TypeError) as exc:
        raise ValueError('invalid client trace, use one intact log') from exc
    return [''.join(c.api for c in batch) for batch in batches(streams[key])]


def summarize(key, before, after, fatal):
    pre = calls(before, key)
    post = calls(after, key)
    overlap = [i for i, s in enumerate(post, 1)
               if s.count('A') == 2 and s.count('I') == 2 and s.count('R') == 1]
    balance = 0
    balanced = None
    for i, s in enumerate(post, 1):
        balance += s.count('A') - s.count('R')
        if overlap and i > overlap[0] and not balance and balanced is None:
            balanced = dict(batch=i, sequence=s)
    return dict(pid=key[0], tid=key[1], base_batches=len(pre),
                post_batches=len(post), first_post=post[:3],
                two_waits_one_release=overlap,
                acquires_minus_releases=balance, first_rebalance=balanced,
                missing_image_check_seen=fatal)


def sessions(lines):
    key, before, after = None, [], None
    for line in lines:
        if CHECK.search(line) and key:
            if after is not None:
                yield summarize(key, before, after, True)
            key = None
            continue
        match = EVENT.search(line)
        if not match:
            continue
        fields = match[2].split()
        if match[1] == 'C' and len(fields) == 6:
            continue  # compositor clock
        thread = tuple(map(int, fields[:2]))
        if match[1] == 'R':
            if thread == key:
                (before if after is None else after).append(line.rstrip())
            continue
        if len(fields) != 11:
            raise ValueError('malformed swapchain record')
        dims = tuple(map(int, fields[2:]))
        if dims == (3840, 2160, 1, 1, 1, 1, 35907, 1, 3):
            if key and after is not None:
                yield summarize(key, before, after, False)
            key, before, after = thread, [], None
        elif thread == key:
            if after is not None or dims != (2560, 1440, 1, 1, 1, 1, 35907, 1, 3):
                raise ValueError('unexpected sequence, expected one browser projection')
            after = []
    if key and after is not None:
        yield summarize(key, before, after, False)


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('log', type=Path, nargs='+')
    for path in parser.parse_args().log:
        with path.open(errors='replace') as lines:
            rows = list(sessions(lines))
        if not rows:
            raise SystemExit(f'{path}: no matched base and projection')
        for row in rows:
            print(json.dumps(dict(log=str(path), **row)))
