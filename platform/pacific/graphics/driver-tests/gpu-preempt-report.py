#!/usr/bin/env python3
# SPDX-License-Identifier: Apache-2.0
"""Summarise KGSL scheduling events from an ftrace text dump.

  gpu-preempt-report.py trace.txt[.gz] [contexts.txt] [--focus CTX]

Per context: how long command batches waited to be written to a ringbuffer, and how long from
there to retirement. Per ringbuffer pair: how long each preemption took from trigger to done.
For the focus context (default: the context on the highest-priority ringbuffer with the most
batches), the worst batches with the preemption that was in flight while they waited.
Times are from the trace clock, in milliseconds.
"""
import gzip, re, sys
from collections import defaultdict

LINE = re.compile(r'\s(\d+\.\d+): (\w+): (.*)$')
KV = re.compile(r'(\w+)=(\S+)')
STYLE = {0: 'default', 1: 'ringbuffer', 2: 'finegrain'}


def pct(v, q):
    if not v:
        return float('nan')
    s = sorted(v)
    return s[min(len(s) - 1, int(q * len(s)))]


def stats(v):
    return 'n=%d p50=%.2f p95=%.2f p99=%.2f max=%.2f' % (len(v), pct(v, .5), pct(v, .95), pct(v, .99), max(v) if v else float('nan'))


def contexts(path):
    out, cur = {}, None
    for line in open(path, errors='replace'):
        m = re.match(r'id: (\d+) type: (\S+) priority: (\d+) process: (.*) \((\d+)\) tid: (\d+)', line)
        if m:
            cur = int(m.group(1))
            out[cur] = dict(type=m.group(2), priority=int(m.group(3)), process=m.group(4), pid=int(m.group(5)), flags='', style='?')
        elif line.startswith('flags:') and cur is not None:
            out[cur]['flags'] = line.strip()
            style = 0
            for h in re.findall(r'0x([0-9a-fA-F]+)', line.split(' priv:')[0]):
                style |= (int(h, 16) >> 25) & 7
            out[cur]['style'] = STYLE.get(style, str(style))
    return out


def main():
    args = [a for a in sys.argv[1:] if not a.startswith('--')]
    focus = int(sys.argv[sys.argv.index('--focus') + 1]) if '--focus' in sys.argv else None
    if not args:
        sys.exit(__doc__)
    ctx = contexts(args[1]) if len(args) > 1 else {}
    op = gzip.open if args[0].endswith('.gz') else open
    queued, submitted = {}, {}
    wait, run, prio, rbof = defaultdict(list), defaultdict(list), {}, {}
    batches = []                      # (ctx, ts, t_queued, t_submitted, t_retired)
    trig, preempt, spans = None, defaultdict(list), []
    first = last = None
    counts = defaultdict(int)
    with op(args[0], 'rt', errors='replace') as f:
        for line in f:
            m = LINE.search(line)
            if not m:
                continue
            t, ev, rest = float(m.group(1)) * 1000, m.group(2), m.group(3)
            first = t if first is None else first
            last = t
            counts[ev] += 1
            kv = dict(KV.findall(rest))
            if ev == 'adreno_cmdbatch_queued':
                queued[(kv['ctx'], kv['ts'])] = t
            elif ev == 'adreno_cmdbatch_submitted':
                k = (kv['ctx'], kv['ts'])
                submitted[k] = t
                c = int(kv['ctx']); prio[c] = int(kv['ctx_prio']); rbof[c] = int(kv.get('rb_id', -1))
                if k in queued:
                    wait[c].append(t - queued[k])
            elif ev == 'adreno_cmdbatch_retired':
                k = (kv['ctx'], kv['ts']); c = int(kv['ctx'])
                if k in submitted:
                    run[c].append(t - submitted[k])
                    batches.append((c, int(kv['ts']), queued.pop(k, None), submitted.pop(k), t))
            elif ev == 'adreno_preempt_trigger':
                m2 = re.search(r'from id=(\d+) to id=(\d+)', rest)
                trig = (t, int(m2.group(1)), int(m2.group(2))) if m2 else None
            elif ev == 'adreno_preempt_done':
                if trig:
                    preempt[(trig[1], trig[2])].append(t - trig[0])
                    spans.append((trig[0], t, trig[1], trig[2]))
                trig = None
    if first is None:
        sys.exit('no trace events found')
    dur = (last - first) / 1000
    print('trace: %.1f s, events: %s' % (dur, ', '.join('%s=%d' % x for x in sorted(counts.items()))))
    print('\ncontexts (ringbuffer id 0 is the highest priority; style is what the context asked for)')
    for c in sorted(set(run) | set(ctx)):
        i = ctx.get(c, {})
        print('  ctx %-4d rb=%-2s prio=%-3s style=%-10s %-5s %-24s batches/s=%6.1f' % (
            c, rbof.get(c, '?'), prio.get(c, i.get('priority', '?')), i.get('style', '?'), i.get('type', '?'), i.get('process', '?'), len(run.get(c, [])) / dur))
        if c in run:
            print('      queued->ringbuffer ms: %s' % stats(wait[c]))
            print('      ringbuffer->retired ms: %s' % stats(run[c]))
    print('\npreemptions (ms from trigger to done)')
    for (a, b), v in sorted(preempt.items()):
        print('  rb %d -> rb %d: %s  (%.1f per s)' % (a, b, stats(v), len(v) / dur))
    if not preempt:
        print('  none recorded')
    if focus is None:
        cands = [c for c in run if rbof.get(c, 9) == min(rbof.values())] if rbof else []
        focus = max(cands, key=lambda c: len(run[c])) if cands else None
    if focus is None:
        return
    print('\nfocus context %d: batches by total time from queued to retired' % focus)
    mine = [b for b in batches if b[0] == focus and b[2] is not None]
    tot = [b[4] - b[2] for b in mine]
    print('  queued->retired ms: %s' % stats(tot))
    for lim in (2, 4, 6, 8, 13.9):
        print('  over %.1f ms: %d of %d (%.1f per 120 s)' % (lim, sum(x > lim for x in tot), len(tot), sum(x > lim for x in tot) * 120 / dur))
    print('  worst 25: time_s total_ms wait_ms run_ms | preemption in flight (ms from its trigger to done, from->to)')
    for b in sorted(mine, key=lambda b: b[2] - b[4])[:25]:
        over = ['%.2f rb%d->rb%d' % (e - s, a, bb) for s, e, a, bb in spans if s < b[4] and e > b[2]]
        print('    %.3f %.2f %.2f %.2f | %s' % (b[2] / 1000, b[4] - b[2], b[3] - b[2], b[4] - b[3], '; '.join(over) or 'none'))
    # What ran on the GPU while the focus context waited: retirements of other contexts inside the worst waits.
    print('  other contexts retiring inside the worst 25 waits (count):')
    inside = defaultdict(int)
    for b in sorted(mine, key=lambda b: b[2] - b[4])[:25]:
        for o in batches:
            if o[0] != focus and b[2] < o[4] < b[4]:
                inside[o[0]] += 1
    for c, n in sorted(inside.items(), key=lambda x: -x[1]):
        print('    ctx %d (%s): %d' % (c, ctx.get(c, {}).get('process', '?'), n))


main()
