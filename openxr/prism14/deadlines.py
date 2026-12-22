#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""Diagnose Prism layer presentation gaps on a 72 Hz Pacific RAM boot."""
import argparse
from bisect import bisect_left, bisect_right
from collections import Counter, defaultdict
import json
from pathlib import Path
import re
from statistics import median

from history import SCAN, distribution, join, read_history

# Native window and ftrace stamps are monotonic, in ns and decimal seconds
# respectively. The KGSL hardware timestamps are GPU active ticks. Never
# compare them directly with a wall-clock timestamp.
EVENT = re.compile(r'^\s*(\S+)-(\d+)\s+\[\d+\].*?\s(\d+)\.(\d{1,9}): (\w+): (.*)$')
PROBE = re.compile(r'adreno_cmdbatch_(queued|submitted|retired)$')


def stream_info(log, index, size):
    """Verify the bounded trace_pipe capture and all four CPU rings."""
    marker = rf'^finished trace={index} bytes=(\d+) truncated=0 tail=0$'
    matches = re.findall(marker, log, re.M)
    if len(matches) != 1 or int(matches[0]) != size or size == 0:
        raise ValueError('incomplete filtered capture or size mismatch')
    heads = list(re.finditer(r'^trace=(\d+) cpu=(\d+) ', log, re.M))
    seen = set()
    for j, head in enumerate(heads):
        if int(head[1]) != index:
            continue
        cpu = int(head[2])
        if cpu in seen:
            raise ValueError('duplicate ring statistics')
        seen.add(cpu)
        block = log[head.end():heads[j+1].start() if j+1 < len(heads) else len(log)]
        fields = dict(re.findall(r'^(overrun|commit overrun|dropped events):\s*(\d+)', block, re.M))
        if len(fields) != 3 or any(int(value) for value in fields.values()):
            raise ValueError('incomplete ring statistics or lost trace data')
    if seen != {0, 1, 2, 3}:
        raise ValueError('missing CPU ring statistics')
    return True


def trace_data(text, layer, streamed=False):
    header = re.search(r'entries-in-buffer/entries-written: (\d+)/(\d+)', text)
    if (not streamed and (not header or header[1] != header[2])) or re.search(r'LOST \d+ EVENTS', text):
        raise ValueError('trace missing header or overwritten')
    # ftrace can evict a comm string while retaining the numeric TID.
    # Resolve SF only when this capture identifies a unique main thread.
    sf_ids = set(re.findall(
        r'^\s*surfaceflinger-(\d+)\s+\[.*tracing_mark_write: B\|\1\|commit \d+$', text, re.M))
    names = defaultdict(set)
    commits, latch, markers, mdp = [], {}, Counter(), []
    batches = defaultdict(dict)
    stages = defaultdict(list)
    for line in text.splitlines():
        if line.startswith('SF '):
            m = re.fullmatch(r'SF (\d+)\.(\d{1,9}) ([IRBW])', line)
            if not m:
                raise ValueError('malformed scheduler sample')
            stages['schedule'].append((int(m[1])*10**9 + int(m[2].ljust(9,'0')),m[3]))
            continue
        m = EVENT.match(line)
        if not m:
            continue
        task, tid, whole, frac, event, payload = m.groups()
        ns = int(whole)*10**9 + int(frac.ljust(9, '0'))
        if event == 'mdp_commit' and payload.startswith('num=0 '):
            mdp.append(ns)
        if event == 'tracing_mark_write' and '|VSYNC-sf|' in payload:
            stages['vsync_sf'].append(ns)
        sf = task == 'surfaceflinger' or (task == '<...>' and sf_ids == {tid})
        if event == 'tracing_mark_write' and sf:
            parts = payload.split('|', 2)
            if len(parts) != 3 or parts[1] != tid:
                continue
            kind, _, name = parts
            if kind == 'B' and re.fullmatch(r'commit \d+', name):
                commits.append(ns)
            elif kind == 'B' and re.fullmatch(r'composite \d+', name):
                stages['composite'].append(ns)
            elif kind == 'B' and name in ('latchBuffers', 'presentAndGetReleaseFences', 'HwcPresentOrValidateDisplay'):
                stages[name].append(ns)
            elif kind == 'I' and name.startswith('latchBuffer ' + layer + ' - '):
                ident = int(name.rsplit(' ', 1)[-1])
                if ident in latch:
                    raise ValueError('duplicate latch marker')
                if commits:
                    latch[ident] = (len(commits)-1, ns)
            elif kind == 'C' and name.startswith('Prev') and name.endswith('|1'):
                markers[name.split()[0]] += 1
        probe = PROBE.fullmatch(event)
        if not probe:
            continue
        fields = dict(re.findall(r'\b(\w+)=(\d+)\b', payload))
        if not int(fields.get('ts', 0)):
            continue  # sync-only queue entries
        key = int(fields['ctx']), int(fields['ts'])
        name = probe[1]
        if name in batches[key]:
            raise ValueError('ambiguous context or timestamp reuse')
        batches[key][name] = ns
        if name == 'queued':
            batches[key].update(task=task, tid=tid)
            if task != '<...>':
                names[tid, key[0]].add(task)
        elif name == 'submitted':
            batches[key]['ticks'] = int(fields['ticks'])
        else:
            batches[key].update(start=int(fields['start']), retire=int(fields['retire']))
    for (ctx, ts), data in batches.items():
        if data.get('task') == '<...>':
            known = names[data['tid'], ctx]
            if len(known) == 1:
                data.update(task=next(iter(known)), inferred=True)
    if any(a >= b for a, b in zip(commits, commits[1:])):
        raise ValueError('nonmonotonic commits')
    return commits, latch, markers, mdp, stages, batches


def gpu_stats(batches, frames, hz):
    if hz <= 0:
        raise ValueError('expected a positive GPU tick rate')
    samples = [f.sample for f in frames]
    if samples != sorted(samples):
        raise ValueError('nonmonotonic post samples')
    stats = defaultdict(list)
    types = Counter()
    contexts = defaultdict(set)
    hz_samples = []
    # Inspect queue order within one context only. External clients on
    # another context can affect latency but cannot be ordered this way.
    warp_contexts = {ctx for (ctx, _), batch in batches.items()
                     if batch.get('task') == 'PrismWarp'}
    preceding = defaultdict(list)
    for (ctx, _), b in batches.items():
        if b.get('task') not in (None, 'PrismWarp', '<...>'):
            preceding[ctx].append(b['queued'])
    for values in preceding.values():
        values.sort()
    adjacency = Counter()
    for (ctx, ts), b in batches.items():
        task = b.get('task')
        if task and task != '<...>':
            contexts[task].add(ctx)
        if not all(k in b for k in ('task', 'queued', 'submitted', 'retired')):
            types['incomplete'] += 1
            continue
        q, s, r = (b[t] for t in ('queued', 'submitted', 'retired'))
        duration = round(((b['retire'] - b['start']) & 0xffffffff) * 1e9 / hz)
        wait = round(((b['start'] - b['ticks']) & 0xffffffff) * 1e9 / hz)
        # The submitted event can follow the start by a few microseconds.
        # Reject implausible conversions instead of claiming seconds of wait.
        if not q <= s <= r or duration > r-q+500000 or wait+duration > r-q+500000:
            types['clock_mismatch'] += 1
            continue
        prev = batches.get((ctx, ts-1), {})
        if ('retire' in prev and (b['start']-prev['retire']) & 0xffffffff < 100
                and r-prev['retired'] > 2000000):
            hz_samples.append(((b['retire']-prev['retire']) & 0xffffffff)*1000 / (r-prev['retired']))
        if task == '<...>':
            types['unresolved_task'] += 1
            continue
        if task != 'PrismWarp':
            stats['other_active'].append(duration)
            if ctx in warp_contexts:
                stats['shared_nonwarp_active'].append(duration)
                types['shared_nonwarp_batches'] += 1
            continue
        j = bisect_right(samples, q)-1
        if j < 0 or q > frames[j].swap or (j > 0 and q <= frames[j-1].swap):
            types['unmatched_warp'] += 1
            continue
        f = frames[j]
        types['matched_warp'] += 1
        if b.get('inferred'):
            types['matched_warp_inferred_comm'] += 1
        stats['sample_to_queue'].append(q-f.sample)
        stats['queue_to_submit_event'].append(s-q)
        stats['warp_wait_active'].append(wait)
        stats['warp_active'].append(duration)
        stats['queue_to_retire_event'].append(r-q)
        if f.ready > 0:
            j = bisect_right(preceding[ctx], q)-1
            if j >= 0:
                delta = q-preceding[ctx][j]
                bucket = 'over_13ms' if f.ready-f.sample > 13000000 else 'at_most_13ms'
                adjacency[bucket] += 1
                if delta < 4000000:
                    adjacency[bucket + '_within_4ms'] += 1
                stats[bucket + '_since_nonwarp_queue'].append(delta)
            stats['retire_event_minus_ready'].append(r-f.ready)
        if prev.get('task') and 'retire' in prev and prev['retired'] >= q:
            phase = 'warp' if prev['task'] == 'PrismWarp' else 'other'
            stats['wait_after_' + phase].append(wait)
            types['behind_' + phase] += 1
    shared = any(contexts['PrismWarp'] & c for k, c in list(contexts.items()) if k != 'PrismWarp')
    return dict(counts=dict(types), shared_context=shared, ticks_per_second=hz,
                same_context_queue_order=dict(adjacency),
                calibration_pairs=len(hz_samples),
                median_contiguous_mhz=round(median(hz_samples),3) if hz_samples else None,
                ms={k:distribution(v) for k, v in stats.items()})


def elapsed_ms(value, start):
    return round((value-start)/1e6, 3) if value is not None else None


def timing(commits, i, frame, actual, stages, mdp):
    start = commits[i]
    stop = commits[i+1] if i+1 < len(commits) else actual + SCAN
    stamps = dict(commit=start, ready=frame.ready, posted=frame.swap, latch=frame.latch, present=actual)
    vsync = stages['vsync_sf']
    index = bisect_right(vsync, start)
    if index:
        stamps['dispatch'] = vsync[index-1]
    for name in ('latchBuffers', 'composite', 'HwcPresentOrValidateDisplay', 'presentAndGetReleaseFences'):
        events = stages[name]
        j = bisect_left(events, start)
        if j < len(events) and events[j] < stop:
            stamps[name] = events[j]
    j = bisect_left(mdp, actual)
    near = mdp[max(j-1,0):j+1]
    if near:
        stamp = min(near, key=lambda t:abs(t-actual))
        if abs(stamp-actual) < 1000000:
            stamps['near_mdp'] = stamp
    return stamps


def scheduled(events, start, end):
    """Bound SF main-thread residency using consecutive trace transitions.

    A blocked task wakes before becoming runnable. A runnable task may also
    be preempted. An unknown or inconsistent transition stays unaccounted.
    """
    if not events or end is None or end <= start:
        return None
    i = max(0, bisect_right(events, (start, 'Z'))-1)
    totals = Counter()
    while i+1 < len(events) and events[i][0] < end:
        a, prev = events[i]
        b, cur = events[i+1]
        span = min(b, end)-max(a, start)
        if span > 0:
            if prev == 'I' and cur in 'BR':
                totals['scheduled'] += span
            elif prev in 'WR' and cur == 'I':
                totals['runnable'] += span
            elif prev == 'B' and cur == 'W':
                totals['asleep'] += span
        i += 1
    totals['unknown'] = end-start-sum(totals.values())
    return {k:totals[k] for k in ('scheduled','runnable','asleep','unknown')}


def stage_by_estimated_slot(stamps, expected, intervening):
    """First observed stage reached after the estimated next panel slot."""
    if intervening:
        return 'intervening_commit'
    for stage in ('commit', 'latch', 'HwcPresentOrValidateDisplay', 'presentAndGetReleaseFences'):
        if stage not in stamps:
            return 'unobserved'
        if stamps[stage] >= expected:
            return stage
    return 'after_present_call'


def trace_stats(data, matched, frames, hz):
    commits, latch, markers, mdp, stages, batches = data
    by_id = {f.id:f for f in frames}
    observed = [(f, *latch[f.id]) for p,d,f in matched if f.id in latch]
    if not observed:
        raise ValueError('no corresponding Prism commit and latch markers')
    # The native latch can fall anywhere between group entry and the
    # layer marker. A deschedule may widen either side of this interval.
    for f, i, ns in observed:
        ix = bisect_right(stages['latchBuffers'], ns)-1
        entry = stages['latchBuffers'][ix] if ix >= 0 else 0
        first = entry-100000 if entry >= commits[i] else max(commits[i]-100000, ns-3000000)
        if f.latch <= 0 or not first <= f.latch <= ns+100000:
            raise ValueError('latch marker mismatches frame history or trace clock')
    if any(i >= j for (_, i, _), (_, j, _) in zip(observed, observed[1:])):
        raise ValueError('ambiguous commit association')
    gaps = []
    counts = Counter()
    stages_late = Counter()
    stage_samples = defaultdict(list)
    profiles = {}
    sched = sorted(stages['schedule'])
    residency = {}
    cpu_samples = defaultdict(list)
    for p, _, f in matched:
        if f.id not in latch:
            continue
        ix = latch[f.id][0]
        stamps = timing(commits, ix, f, p, stages, mdp)
        profiles[f.id] = stamps
        cpu = scheduled(sched, commits[ix], stamps.get('presentAndGetReleaseFences'))
        if cpu:
            residency[f.id] = {k:round(v/1e6,3) for k,v in cpu.items()}
            for k,v in cpu.items():
                cpu_samples[k].append(v)
        for name, stamp in stamps.items():
            if name != 'commit':
                stage_samples[name].append(stamp-commits[ix])
    if any(a.id >= b.id for (a,_,_), (b,_,_) in zip(observed, observed[1:])):
        raise ValueError('nonmonotonic trace frame IDs')
    for (p, _, a), (u, _, b) in zip(matched, matched[1:]):
        if a.id not in latch or b.id not in latch:
            continue
        ia, ib = latch[a.id][0], latch[b.id][0]
        counts['intervals'] += 1
        empty = commits[ia+1:ib]
        counts['commits_between_latches'] += len(empty)
        missed = round((u-p)/SCAN)-1
        if missed < 1:
            continue
        counts['gaps'] += 1
        counts['missing_slots'] += missed
        attempted = [by_id[i] for i in range(a.id+1,b.id+1)]
        ready = [max(f.ready, f.swap) for f in attempted if f.ready > 0 and f.swap > 0]
        slack = []
        for stamp in empty:
            lead = stamp - min(ready) if ready else None
            if lead is not None and lead >= 1000000:
                cause = 'posted_ready_before_commit'
            elif len(ready) < len(attempted):
                cause = 'unknown'
            elif min(f.sample for f in attempted) > stamp:
                cause = 'not_sampled_at_commit'
            elif min(f.ready for f in attempted) > stamp:
                cause = 'acquire_pending_at_commit'
            else:
                cause = 'close_or_pending_post'
            counts[cause] += 1
            slack.append(round(lead/1e6, 3) if lead is not None else None)
        commit_gap = commits[ib]-commits[ia]
        if not empty:
            if commit_gap > 1.5*SCAN:
                counts['long_commit_interval'] += 1
            elif b.latch-a.latch > 1.5*SCAN:
                counts['long_latch_interval'] += 1
            else:
                counts['after_latch'] += 1
        stamps = profiles[b.id]
        # A missing slot has no presentation timestamp. Keep this estimate
        # separate from the measured commit, latch and device timestamps.
        expected = p+SCAN
        stage = stage_by_estimated_slot(stamps, expected, empty)
        stages_late[stage] += 1
        gaps.append(dict(frame=b.id, slots=missed, intervening_commit_slack_ms=slack,
                         first_stage_after_estimated_slot=stage,
                         from_commit_ms={k:elapsed_ms(t, commits[ib]) for k,t in stamps.items()},
                         commit_to_present_call_cpu_ms=residency.get(b.id),
                         expected_first_slot_after_commit_ms=elapsed_ms(expected, commits[ib]),
                         commit_interval_ms=round(commit_gap/1e6, 3),
                         latch_interval_ms=round((b.latch-a.latch)/1e6, 3),
                         present_interval_ms=round((u-p)/1e6, 3)))
    return dict(commits=len(commits), mdp_commits=len(mdp), present_markers=dict(markers),
                stage_counts={k:len(v) for k,v in stage_samples.items()},
                sf_scheduler_events=len(sched), scheduler_intervals=len(residency),
                commit_to_present_call_cpu_ms={k:distribution(v) for k,v in cpu_samples.items()},
                from_commit_ms={k:distribution(v) for k,v in stage_samples.items()},
                dispatch_gap_ms=distribution(b-a for a,b in zip(stages['vsync_sf'], stages['vsync_sf'][1:])),
                marker_latches=len(observed), commit_gap_ms=distribution(b-a for a,b in zip(commits,commits[1:])),
                commit_to_latch_ms=distribution(f.latch-commits[i] for f,i,_ in observed),
                first_stage_after_estimated_slot=dict(stages_late),
                counts=dict(counts), gaps=gaps, gpu=gpu_stats(batches, frames, hz))


def report(log, timeline, trace=None, hz=19200000, streamed=False):
    stats, rows = join(log, timeline)
    frames = read_history(log)
    if stats['history_errors'] or stats['unreported_ids'] or stats['valid_latches'] != len(rows):
        raise ValueError('incomplete post or latch evidence')
    if len(rows) < 2:
        raise ValueError('at least two presentations required')
    result = {k:stats[k] for k in ('matched','missing_slots','gap_count','pose_over_3_ticks',
                                    'repeated','sources','unseen_pairs','time_s','timing_ms')}
    posts = {f.id:f for f in frames}
    gap = Counter()
    ordinary = []
    prior_ready, before_previous, stale = 0, 0, 0
    typical = round(median(p-f.latch for p,d,f in rows))
    for (p, _, a), (u, _, b) in zip(rows, rows[1:]):
        candidates = [posts[i] for i in range(a.id+1, b.id+1)]
        if any(f.present > 0 for f in candidates[:-1]):
            raise ValueError('unmatched intervening presentation')
        prior_ready += int(b.ready <= a.latch)
        before_previous += int(max(b.ready,b.swap) <= a.latch)
        missed = round((u-p)/SCAN)-1
        if missed < 1:
            if b.id == a.id + 1:
                ordinary.append(a.latch - max(b.ready, b.swap))
            continue
        stale += sum(p+j*SCAN-a.sample > 3*SCAN for j in range(1, missed+1))
        expected = p+SCAN-typical
        if any(f.ready > 0 and max(f.swap, f.ready) <= expected-1000000 for f in candidates):
            gap['ready_early'] += 1
        elif any(f.ready <= 0 for f in candidates):
            gap['unknown'] += 1
        elif min(f.sample for f in candidates) > expected+1000000:
            gap['sample_late'] += 1
        elif min(f.ready for f in candidates) > expected+1000000:
            gap['acquire_late'] += 1
        else:
            gap['close_or_pending_post'] += 1
    result.update(posted_and_ready_at_prior_latch=before_previous, ready_at_prior_latch=prior_ready,
                  ordinary_intervals=len(ordinary),
                  previous_latch_shortfall_ms=distribution(-v for v in ordinary),
                  estimated_headroom_pct_at_lead_shift_ms={
                      str(delta):round(100*sum(t + delta*1000000 >= 1000000 for t in ordinary)/len(ordinary), 2)
                      for delta in (0, 1, 2, 3, 4) if ordinary},
                  held_slots_estimated_over_3_ticks=stale, estimated_first_latch=dict(gap),
                  superseded_posts=rows[-1][2].id-rows[0][2].id+1-len(rows))
    if trace is not None:
        layers = set(re.findall(r'^(?:LAYER=)?(org\.gorevival\.xr14\.[^\s]+PrismSurface#\d+)$', timeline, re.M))
        if len(layers) != 1:
            raise ValueError('expected one layer')
        result['trace'] = trace_stats(trace_data(trace, layers.pop(), streamed), rows, frames, hz)
    return result


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('log', type=Path)
    parser.add_argument('timeline', type=Path)
    parser.add_argument('--trace', type=Path)
    parser.add_argument('--trace-log', type=Path)
    parser.add_argument('--gpu-hz', type=int, default=19200000)
    args = parser.parse_args()
    streamed = False
    if args.trace_log:
        ix = re.fullmatch(r'trace(\d+)', args.trace.name) if args.trace else None
        if not ix:
            parser.error('--trace-log requires --trace ending in traceN')
        streamed = stream_info(args.trace_log.read_text(), int(ix[1]), args.trace.stat().st_size)
    print(json.dumps(report(args.log.read_text(errors='replace'), args.timeline.read_text(),
                            args.trace.read_text(errors='replace') if args.trace else None, args.gpu_hz, streamed), indent=2))
