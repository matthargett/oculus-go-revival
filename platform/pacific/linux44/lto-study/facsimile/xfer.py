#!/usr/bin/env python3
"""Transfer table: kernel-mode instructions per workload for several kernels.
usage: xfer.py LOGDIR LABEL=KERNEL [LABEL=KERNEL ...]

Reads LOGDIR/m-KERNEL-run*.log (qrun-fax.sh measure: xr_setup, xr_frames,
binder, ashmem, sw_sync) and LOGDIR/q-KERNEL-run*.log (tools/qrun.sh: the
syscall benchmark, reported as the sum of its ten tests). Values are the
perf kernel-only instruction counts (pmu_kernel), mean over runs; a run's
value is the mean of its passes. Percentages are against the first kernel.
spread = (max - min) / mean over the runs, in percent."""
import glob, os, re, statistics, sys

def parse(path):
    d = {}
    for line in open(path, errors='replace'):
        m = re.search(r'RESULT (\S+)\s+iters=(\d+) insns=(\d+) per_iter=(\d+) pmu_kernel=(-?\d+) pmu_user=(-?\d+)', line)
        if m:
            d.setdefault(m.group(1), []).append(int(m.group(5)))
    return {k: statistics.mean(v) for k, v in d.items()}

logdir = sys.argv[1]
kern = [a.split('=') for a in sys.argv[2:]]
cols = ['syscall', 'xr_frames', 'xr_setup', 'binder', 'ashmem', 'sw_sync']
data = {}
for label, k in kern:
    runs = {c: [] for c in cols}
    for p in sorted(glob.glob(os.path.join(logdir, 'q-%s-run*.log' % k))):
        r = parse(p)
        if r: runs['syscall'].append(sum(r.values()))
    for p in sorted(glob.glob(os.path.join(logdir, 'm-%s-run*.log' % k))):
        r = parse(p)
        for c in cols[1:]:
            if c in r: runs[c].append(r[c])
    data[label] = runs

print('%-10s' % 'kernel' + ''.join(' %26s' % c for c in cols))
print('%-10s' % '' + ''.join(' %12s %7s %5s' % ('insns', 'd%', 'spr%') for _ in cols))
base = data[kern[0][0]]
for label, _ in kern:
    row = '%-10s' % label
    for c in cols:
        v = data[label][c]; b = base[c]
        if not v or not b:
            row += ' %26s' % 'no data'; continue
        m = statistics.mean(v)
        row += ' %12.0f %+7.2f %5.2f' % (m, (m - statistics.mean(b)) / statistics.mean(b) * 100, (max(v) - min(v)) / m * 100)
    print(row + '   (runs: %d syscall, %d monado)' % (len(data[label]['syscall']), len(data[label]['xr_frames'])))
