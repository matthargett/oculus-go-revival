# SPDX-License-Identifier: GPL-3.0-only
"""Summarize one uninterrupted, process-filtered Prism launch per log file."""
import json
from pathlib import Path
import re
import sys


def summarize(text):
    sizes = re.findall(r'eye=(\d+x\d+) source=(\d+x\d+) mode=uniform samples=1 filter=linear', text)
    if len(sizes) != 1:
        raise ValueError('need one uniform launch with its source and eye dimensions')
    windows = []
    draws = []
    for line in text.splitlines():
        match = re.search(r'XR_(CLIENT|DRAW) (n=\d+ .*)', line)
        if not match:
            continue
        row = {k: int(v) for k, v in re.findall(r'(\w+)=(-?\d+)(?=\s|$)', match[2])}
        series = windows if match[1] == 'CLIENT' else draws
        if row['n'] != 24 or row['frame'] != 36 + 24*len(series):
            raise ValueError('missing, repeated or restarted timing window')
        if series is windows:
            if row['elapsed_ns'] <= 0 or (series and row['ns'] - series[-1]['ns'] != row['elapsed_ns']):
                raise ValueError('discontinuous submit intervals')
        series.append(row)
    if not windows:
        raise ValueError('no complete submit windows')
    ns = sum(r['elapsed_ns'] for r in windows)
    n = sum(r['n'] for r in windows)
    report = dict(eye=sizes[0][0], source=sizes[0][1], windows=len(windows),
                  submissions=n, seconds=round(ns/1e9, 6), submissions_per_second=round(n*1e9/ns, 4),
                  worst_window_per_second=round(min(r['n']*1e9/r['elapsed_ns'] for r in windows), 4),
                  worst_window_p95_us=max(r['p95_us'] for r in windows),
                  max_us=max(r['max_us'] for r in windows))
    if draws:
        samples = sum(r['gpu_n'] for r in draws)
        report.update(draw_windows=len(draws), gpu_samples=samples,
                      gpu_invalid=sum(r['invalid'] for r in draws),
                      gpu_pending=sum(r['pending'] for r in draws))
        for field in ('gpu', 'scene', 'lighting', 'resolve'):
            if samples and all(r[field]>=0 for r in draws if r['gpu_n']):
                report[field + '_us'] = round(sum(r[field]*r['gpu_n'] for r in draws)/samples, 2)
    return report


if __name__ == '__main__':
    if len(sys.argv) < 2:
        raise SystemExit('usage: python3 summary.py <log> [<log> ...]')
    for name in sys.argv[1:]:
        try:
            print(json.dumps(dict(log=name, **summarize(Path(name).read_text()))))
        except (KeyError, ValueError) as error:
            raise SystemExit(f'{name}: {error}')
