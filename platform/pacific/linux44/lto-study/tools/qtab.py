#!/usr/bin/env python3
"""qtab.py BASE=log1,log2 NAME=log1,log2 ...  -- per-test instruction counts (mean of all passes of all runs) and % vs first"""
import sys, re, statistics
def parse(path):
    d = {}
    for line in open(path, errors='replace'):
        m = re.search(r'RESULT (\S+)\s+iters=(\d+) insns=(\d+) per_iter=(\d+) pmu_kernel=(-?\d+) pmu_user=(-?\d+)', line)
        if m:
            d.setdefault(m.group(1), []).append((int(m.group(3)), int(m.group(5)), int(m.group(6)), int(m.group(2))))
    return d
variants = []
for a in sys.argv[1:]:
    name, logs = a.split('=')
    runs = [parse(l) for l in logs.split(',')]
    variants.append((name, runs))
tests = list(variants[0][1][0].keys())
def stats(runs, t, idx):
    vals = [p[idx] for r in runs for p in r.get(t, [])]
    return (statistics.mean(vals), min(vals), max(vals), len(vals)) if vals else (float('nan'),0,0,0)
for idx, label in ((0, 'icount instructions (CLOCK_MONOTONIC ns delta, 1 insn = 1 ns)'), (1, 'PMU kernel-mode instructions (perf_event, exclude_user)')):
    print('==', label)
    hdr = '%-14s' % 'test'
    for name, _ in variants:
        hdr += ' %14s %8s %7s' % (name, 'd%', 'spread%')
    print(hdr)
    tot = [0.0] * len(variants)
    for t in tests:
        row = '%-14s' % t
        base = stats(variants[0][1], t, idx)[0]
        for i, (name, runs) in enumerate(variants):
            mean, lo, hi, n = stats(runs, t, idx)
            tot[i] += mean
            row += ' %14.0f %+8.2f %7.2f' % (mean, (mean - base) / base * 100, (hi - lo) / mean * 100)
        print(row)
    row = '%-14s' % 'TOTAL'
    for i in range(len(variants)):
        row += ' %14.0f %+8.2f %7s' % (tot[i], (tot[i] - tot[0]) / tot[0] * 100, '')
    print(row)
