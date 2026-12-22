#!/usr/bin/env python3
# SPDX-License-Identifier: BSD-3-Clause
"""Aggregate Linux task schedstat samples without summing concurrent threads."""
import argparse
from collections import defaultdict
from pathlib import Path


def intervals(lines, start, end):
    last = {}
    rows = defaultdict(lambda: [0, 0, 0, 0])
    for line in lines:
        fields = line.rstrip().split(maxsplit=7)
        if len(fields) != 8:
            continue
        stamp = float(fields[0])
        if not start <= stamp <= end:
            continue
        pid, tid, nice, cpu, ready, count = map(int, fields[1:7])
        key = (pid, tid, nice, fields[7])
        old = last.get(key)
        last[key] = stamp, cpu, ready, count
        if not old:
            continue
        delta = [stamp-old[0], cpu-old[1], ready-old[2], count-old[3]]
        if delta[0] <= 0 or delta[0] > 2 or min(delta) < 0:
            continue
        rows[key] = [a+b for a, b in zip(rows[key], delta)]
    return rows


def main():
    arg = argparse.ArgumentParser(description=__doc__)
    arg.add_argument('path', type=Path)
    arg.add_argument('start', type=float)
    arg.add_argument('end', type=float)
    args = arg.parse_args()
    with args.path.open() as f:
        rows = intervals(f, args.start, args.end)
    print('pid tid nice observed_s cpu_ms/s runnable_ms/s runs/s thread')
    for key, (dt, cpu, ready, count) in sorted(rows.items(), key=lambda item: -item[1][2]):
        if cpu+ready > 1000000:
            print(*key[:3], round(dt, 2), round(cpu/1e6/dt, 2), round(ready/1e6/dt, 2),
                  round(count/dt, 1), key[3])


if __name__ == '__main__':
    main()
