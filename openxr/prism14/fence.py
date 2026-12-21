#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""Join Prism history, KGSL batch order, first-eye tickets and actual layer intervals.

Input directories are archive-style per-app
captures, or pass explicit paths for an in-progress run. No cached results used.
"""
import argparse
from bisect import bisect_left, bisect_right
from collections import Counter, defaultdict, namedtuple
import gzip
import json
from pathlib import Path
import re

from deadlines import stream_info, trace_data
from history import SCAN, distribution, intervals, read_history

Ticket = namedtuple('Ticket', 'pair enter locked due out eye timeout waited')
PATTERN = re.compile('PacificXR XR_TICKET ' + ' '.join(k+r'=(\d+)' for k in Ticket._fields)+r'\s*')
HZ = 19200000


Present = namedtuple('Present', 'pair begin dequeued sample submit enter returned out')
PRESENT = re.compile('PacificXR XR_PRESENT '+' '.join(k+r'=(\d+)' for k in Present._fields)+r'\s*')


def presentations(log,frames):
    """Match sparse WSI timings to both source and exact worker timestamps."""
    pmap = {f.sample:f for f in frames}
    expected = sum(f.swap-f.begin >= 5000000 for f in frames)
    seen,prev = {},0
    counts = Counter(expected_in_history=expected)
    for line in log.splitlines():
        if not line.startswith('PacificXR XR_PRESENT '):
            continue
        m = PRESENT.fullmatch(line)
        if not m:
            raise ValueError('malformed present')
        p = Present(*map(int,m.groups()))
        # The 203 replay generator omitted the submit marker. Preserve
        # all other exact timestamps without fabricating a submit time.
        stamps = p[1:] if p.submit else p[1:4]+p[5:]
        if not (0 < p.pair and prev <= p.begin and p.out-p.begin >= 5000000
                and list(stamps) == sorted(stamps)):
            raise ValueError('duplicate or inconsistent WSI timings')
        prev = p.out
        counts['logged'] += 1
        if not p.submit:
            counts['missing_submit'] += 1
        f = pmap.get(p.sample)
        if not f:
            counts['tail_or_outside_history' if p.sample > frames[-1].sample else 'missing_history'] += 1
            continue
        if (p.pair,p.begin,p.out) != (f.pair,f.begin,f.swap):
            raise ValueError('WSI fields disagree with frame history')
        seen[f.id] = p
    if not counts['logged']:
        return {},None
    counts.update(joined=len(seen),unlogged=expected-len(seen))
    return seen,counts


def present_times(p):
    phases = dict(dequeue=p.dequeued-p.begin,lock_to_pose=p.sample-p.dequeued,
                  present_call=p.returned-p.enter,after_present=p.out-p.returned)
    if p.submit:
        phases.update(record=p.submit-p.sample,submit_to_present=p.enter-p.submit)
    return phases


def tickets(log):
    by_pair = {}
    last_eye = 0
    for line in log.splitlines():
        if not line.startswith('PacificXR XR_TICKET '):
            continue
        m = PATTERN.fullmatch(line)
        if not m:
            raise ValueError('malformed ticket')
        t = Ticket(*map(int, m.groups()))
        if not (t.pair > 0 and t.pair not in by_pair and last_eye <= t.enter <= t.locked <= t.out <= t.eye
                and ((t.due > 0 and -3000000 <= t.locked - t.due < SCAN)
                     or t.locked-t.enter >= 5000000) and t.timeout <= t.waited <= 1):
            raise ValueError('duplicate or inconsistent ticket')
        by_pair[t.pair] = t
        last_eye = t.eye
    return by_pair


def windows(log):
    """Only the reporting window can be identified, never individual timeouts."""
    out = {}
    row = last = 0
    data = {}
    for line in log.splitlines():
        if line.startswith('PacificXR XR_HISTORY row '):
            row = int(line.split()[3])+6
        if line.startswith(('PacificXR XR_HANDOFF ', 'PacificXR XR_WARP ')):
            data.update((k,int(v)) for k,v in re.findall(r'(wait|timeout|posts|busy)=(\d+)',line))
        if line.startswith('PacificXR XR_WARP '):
            if data.get('posts') == row-last:
                for i in range(last+1,row+1):
                    out[i] = data
            last, data = row, {}
    return out


def due(previous, phase, deferred, early_present=None):
    """Bound lastWarp by begin and sample. Ambiguous grid crossings stay unknown."""
    def next_grid(stamp):
        earliest = max(previous.swap-SCAN//4,stamp+SCAN//2)
        return phase+((earliest-phase+SCAN-1)//SCAN+int(deferred))*SCAN
    lo = next_grid(previous.begin)
    # A slow repeat may arm before unlock, after vkQueuePresentKHR returned.
    # Keep the target only if both endpoints produce the same grid slot.
    if early_present:
        lo = due(previous._replace(swap=early_present.returned),phase,deferred)
    return lo if lo == next_grid(previous.sample) else None


def ticks(a,b):
    return round(((a-b)&0xffffffff)*1_000_000_000/HZ)


def measured(b):
    if not all(k in b for k in ('queued','submitted','retired','ticks','start','retire')):
        return None
    q, s, r = (b[k] for k in ('queued','submitted','retired'))
    wait = ticks(b['start'],b['ticks'])
    work = ticks(b['retire'],b['start'])
    if not (0 < q <= s <= r and wait+work <= r-q+500000):
        return None
    return wait, work


def batch_index(frames,batches):
    samples = [f.sample for f in frames]
    if any(not 0 < f.begin <= f.sample <= f.swap for f in frames) or any(
            a.swap >= b.sample for a,b in zip(frames,frames[1:])):
        raise ValueError('overlapping worker windows')
    warp = {}
    for key,b in batches.items():
        if b.get('task') != 'PrismWarp':
            continue
        q = b['queued']
        i = bisect_right(samples,q)-1
        if i < 0 or q > frames[i].swap:
            continue
        post = frames[i].id
        if post in warp:
            raise ValueError('multiple worker batches per post')
        warp[post] = key
    return warp


def sources(frames,batches,contexts,events):
    """Require a unique producer enqueue between adjacent observed publications."""
    pub = {}
    for f in frames:
        if pub.setdefault(f.pair,f.publish) != f.publish:
            raise ValueError('inconsistent source publication')
    for pair,t in events.items():
        if t.enter < pub.get(pair-1,0) or t.eye > pub.get(pair,t.eye):
            raise ValueError('ticket outside source publication window')
    matched = {}
    for ctx in contexts:
        seq = sorted((b['queued'],key) for key,b in batches.items()
                     if key[0] == ctx and b.get('task') == 'Thread-2')
        stamps = [q for q,_ in seq]
        for pair,end in pub.items():
            if pair-1 not in pub:
                continue
            i,j = bisect_right(stamps,pub[pair-1]),bisect_right(stamps,end)
            if j != i+1:
                continue
            q,key = seq[i]
            # ftrace records microsecond precision.
            if pair in events and q+1000 < events[pair].eye:
                raise ValueError('producer queued before first eye acquisition')
            matched[key] = pair
    return matched


def exact(frames,layer,commits,latch,entries):
    lookup = {}
    for f in frames:
        if not f.status and f.ready > 0:
            if f.ready in lookup:
                raise ValueError('ambiguous acquire fence')
            lookup[f.ready] = f
    last_id,last_commit = 0,-1
    rows = []
    for p,_,r in layer:
        f = lookup.get(r)
        if not f or f.present not in (-2,-1,0,p) or f.latch <= 0 or f.id not in latch:
            rows.append(None)
            continue
        i,stamp = latch[f.id]
        ix = bisect_right(entries,stamp)-1
        entry = entries[ix] if ix >= 0 else 0
        low = entry-100000 if entry >= commits[i] else max(commits[i]-100000,stamp-3000000)
        if f.id <= last_id or i <= last_commit or not low <= f.latch <= stamp+100000:
            raise ValueError('ambiguous order or latch timestamp')
        last_id,last_commit = f.id,i
        rows.append((p,f,i))
    return rows


def ms(ns):
    return round(ns/1e6,3)


def worker(f,prior,target,phase,key,batches,pairs,events,cut):
    flags = {}
    times = dict(begin_to_pose=f.sample-f.begin,pose_to_ready=f.ready-f.sample,
                 publish_to_pose=f.sample-f.publish)
    if target is not None:
        times.update(begin_minus_due=f.begin-target,pose_minus_due=f.sample-target,
                     prior_swap_minus_due=prior.swap-target)
    if key is None or not measured(batches[key]):
        return flags,times
    ctx,seq = key
    b = batches[key]
    q = b['queued']
    wait,work = measured(b)
    flags['warp'] = True
    times.update(pose_to_queue=q-f.sample,queue_to_submit=b['submitted']-q,
                 queue_to_swap=f.swap-q,warp_wait=wait,warp_work=work,
                 retire_to_ready=f.ready-b['retired'])
    if cut:
        times['warp_retire_minus_commit'] = b['retired']-cut
    prev = ctx,seq-1
    a = batches.get(prev,{})
    if not measured(a) or not a['queued'] < q:
        return flags,times
    if a.get('task') == 'PrismWarp':
        flags['after_warp'] = True
    if a.get('task') != 'Thread-2':
        return flags,times
    flags['after_producer'] = True
    pwait,pwork = measured(a)
    pq = a['queued']
    times.update(producer_to_warp_queue=q-pq,producer_wait=pwait,producer_work=pwork)
    times['producer_submit_delay'] = a['submitted']-pq
    if prior:
        times['producer_minus_prior_swap'] = pq-prior.swap
    if cut:
        times['producer_retire_minus_commit'] = a['retired']-cut
    if target is not None:
        times['producer_minus_due'] = pq-target
        flags['producer_after_due'] = pq >= target
        flags['same_app_slot'] = (target-phase)%(2*SCAN) == 0 and target <= pq < target+SCAN
    pair = pairs.get(prev)
    if pair is not None:
        flags['producer_pair'] = pair
        flags['sampled_producer'] = f.pair == pair
        flags['queued_next_pair'] = f.pair+1 == pair
        if pair in events:
            t = events[pair]
            flags.update(ticket=True,timeout=bool(t.timeout),waited=bool(t.waited),
                         no_ticket=not t.due,early_ticket=t.locked<t.due,
                         due_matches=target==t.due)
            times.update(gate=t.locked-t.enter,
                         yield_elapsed=t.out-t.locked,eye=t.eye-t.out,
                         producer_after_eye=pq-t.eye)
            if t.due:
                times.update(locked_minus_ticket=t.locked-t.due,begin_minus_ticket=f.begin-t.due)
    # This comparison uses GPU active ticks only. A wall-clock retirement
    # tracepoint is not the start/end of an actual GPU instruction.
    gap = ticks(b['start'],a['retire'])
    if gap <= 5200 and gap <= wait and a['retired'] >= q:
        flags['contiguous'] = True
        times['producer_overlap'] = min(pwork,wait-gap)
        times['wait_outside_producer'] = wait-times['producer_overlap']
    return flags,times


def ticket_summary(events,frames,phase,deferred,pairs,warp,batches,observed,presents=None):
    """Join the targeted worker by its armed grid time, including superseded posts."""
    targets = defaultdict(list)
    for a,b in zip(frames,frames[1:]):
        if a.id+1 == b.id:
            targets[due(a,phase,a.id in deferred,(presents or {}).get(a.id))].append(b)
    by_pair = defaultdict(list)
    for key,pair in pairs.items():
        by_pair[pair].append(key)
    counts,rows = Counter(),[]
    for pair,t in events.items():
        outcome = 'timeout' if t.timeout else 'signalled' if t.waited else 'skipped'
        counts[outcome] += 1
        row = dict(pair=pair,outcome=outcome,locked_ms=ms(t.locked-t.due) if t.due else None,
                   gate_ms=ms(t.locked-t.enter),yield_ms=ms(t.out-t.locked),eye_ms=ms(t.eye-t.out))
        rows.append(row)
        early = t.locked<t.due
        if not t.due:
            counts['no_due'] += 1
            continue
        if early:
            counts['early_'+outcome] += 1
        candidates = targets[t.due]
        if len(candidates) != 1:
            counts['uncertain_target'] += 1
            continue
        f, = candidates
        row.update(post=f.id,source=f.pair,begin_ms=ms(f.begin-t.due),pose_ms=ms(f.sample-t.due),
                   group=observed.get(f.id,'not_joined'))
        if f.id not in warp or len(by_pair[pair]) != 1:
            counts['unknown_order'] += 1
            continue
        wk = warp[f.id]
        pk, = by_pair[pair]
        if wk[0] != pk[0]:
            counts['unknown_order'] += 1
            continue
        b,a = batches[wk],batches[pk]
        if (wk[1] < pk[1]) != (b['queued'] < a['queued']):
            raise ValueError('KGSL enqueue order disagrees with sequence')
        order = 'producer_first' if pk[1] < wk[1] else 'worker_first'
        row.update(order=order,producer_ms=ms(a['queued']-t.due),
                   worker_ms=ms(b['queued']-t.due),adjacent=abs(pk[1]-wk[1]) == 1)
        if early:
            counts['early_'+outcome+'_'+order+'_'+row['group']] += 1
        counts[outcome+'_'+order] += 1
        counts[outcome+'_'+order+'_'+row['group']] += 1
    return dict(counts=counts,details=rows)


def predecessors(f,by_id):
    """CPU swap completion after a repeat's acquire fence already signalled."""
    flags,ns = {},{}
    complete = True
    for lag in (1,2):
        prev = by_id.get(f.id-lag)
        older = by_id.get(f.id-lag-1)
        if not prev or not older or prev.status or not prev.ready > 0:
            complete = False
            continue
        name = f'prior{lag}_'
        ns[name+'pose_to_swap'] = prev.swap-prev.sample
        ns[name+'ready_to_swap'] = prev.swap-prev.ready
        if prev.sample <= prev.request <= prev.swap:
            ns[name+'request_to_swap'] = prev.swap-prev.request
        if (prev.pair == older.pair and prev.swap-prev.sample >= 10000000
                and prev.swap-prev.ready >= 5000000):
            flags[name+'late_repeat'] = True
            flags['recent_late_repeat'] = True
    flags['both_prior_covered'] = complete
    return flags,ns


def callbacks(trace,status,index):
    """Condensed driver callback entry markers, never raw kernel names or pointers."""
    stats = re.findall(rf'^kgsl_fence trace={index} reg=([01]) fire=([01]) seen=(\d+) bytes=(\d+) omitted=(\d+)$',
                       status,re.M)
    if not stats:
        if re.search(r'^KF |^kgsl_fence trace='+str(index)+r' ',trace+'\n'+status,re.M):
            raise ValueError('missing callback coverage record')
        return {},None
    if len(stats)!=1:
        raise ValueError('ambiguous callback coverage')
    reg,fire,seen,size,omitted = map(int,stats[0])
    summary = Counter(registered=reg,enabled=fire,events_seen=seen,bytes=size,omitted=omitted)
    entries = defaultdict(lambda:defaultdict(list))
    total = 0
    for line in trace.splitlines(keepends=True):
        if not line.startswith('KF '):
            continue
        total += len(line)
        m = re.fullmatch(r'KF (\d+)\.(\d{1,9}) ([RF]) ([1-9]\d*) ([1-9]\d*)\n',line)
        if not m:
            raise ValueError('malformed KGSL callback')
        key = int(m[4]),int(m[5])
        entries[key][m[3]].append(int(m[1])*10**9+int(m[2].ljust(9,'0')))
        summary['register_rows' if m[3]=='R' else 'fire_rows'] += 1
    if total!=size or seen < summary['register_rows']+summary['fire_rows']:
        raise ValueError('callback coverage mismatch')
    if not (reg and fire) or omitted:
        return {},summary
    result = {}
    for key,rows in entries.items():
        r,f = rows['R'],rows['F']
        if len(r)!=1 or len(f)!=1 or f[0] < r[0]:
            summary['ambiguous_or_incomplete'] += 1
        else:
            result[key] = r[0],f[0]
    summary['paired'] = len(result)
    return result,summary


def callback_times(f,key,batches,events):
    if key not in events or not measured(batches[key]):
        return {}
    reg,fire = events[key]
    b = batches[key]
    if reg+1000 < b['queued']:
        return {}
    ns = dict(register_minus_queue=reg-b['queued'],fire_minus_retire=fire-b['retired'],
              ready_minus_fire=f.ready-fire)
    nxt = batches.get((key[0],key[1]+1),{})
    if nxt.get('task')=='PrismWarp' and measured(nxt):
        ns['fire_minus_next_submit'] = fire-nxt['submitted']
        ns['next_queue_to_submit'] = nxt['submitted']-nxt['queued']
    return ns


def analyze(log,timeline,trace,streamed,status='',index=0):
    callback_by_key,callback_stats = callbacks(trace,status,index)
    log = log.split('Prism eye=')[-1]
    frames,layer = read_history(log),intervals(timeline)
    phase, = map(int,re.findall(r'XR_PANEL aligned=1 .*phase_ns=(\d+)',log))
    if phase >= SCAN or re.findall(r'XR_GRID scan_ns=(\d+)',log) != [str(SCAN)]:
        raise ValueError('need a single anchored Pacific grid')
    name, = set(re.findall(r'^(?:LAYER=)?(org\.gorevival\.xr14\.[^\s]+PrismSurface#\d+)$',timeline,re.M))
    commits,latch,_,_,stages,batches = trace_data(trace,name,streamed)
    rows = exact(frames,layer,commits,latch,stages['latchBuffers'])
    events = tickets(log)
    presents,present_stats = presentations(log,frames)
    warp = batch_index(frames,batches)
    pairs = sources(frames,batches,{key[0] for key in warp.values()},events)
    by_id = {f.id:f for f in frames}
    deferred,stats = {},windows(log)
    if 'PacificXR XR_RECOVER ' in log:
        # Recovery is a separate feature. Never infer the regular grid
        # across a deliberate deferral if its decoder is unavailable.
        try:
            from recovery import markers
        except ImportError as e:
            raise ValueError("XR_RECOVER capture needs the matching recovery.py") from e
        deferred = dict(markers(log))
    groups = defaultdict(Counter)
    samples = defaultdict(lambda:defaultdict(list))
    detail = []
    counts = Counter(layer_rows=len(rows),matched_rows=sum(bool(row) for row in rows),
                     layer_missing_slots=sum(max(0,round((b[0]-a[0])/SCAN)-1) for a,b in zip(layer,layer[1:])),
                     tickets=len(events),tickets_timeout=sum(t.timeout for t in events.values()))
    ticket_pairs,observed = set(),{}
    for a,b in zip(rows,rows[1:]):
        if not a or not b:
            continue
        start,old,i = a
        shown,f,j = b
        missing = max(0,round((shown-start)/SCAN)-1)
        counts['intervals'] += 1
        counts['missing_slots'] += missing
        counts['gaps'] += int(missing>0)
        cut = commits[j-1] if j>i+1 else None
        prior = by_id.get(f.id-1)
        target = due(prior,phase,prior.id in deferred,presents.get(prior.id)) if prior else None
        flags,ns = worker(f,prior,target,phase,warp.get(f.id),batches,pairs,events,cut)
        past,history_ns = predecessors(f,by_id)
        flags.update(past)
        ns.update(history_ns)
        for lag in (0,1,2):
            p = presents.get(f.id-lag)
            if p:
                label = ('prior%d_'%lag if lag else '')
                flags[label+'present_logged'] = True
                ns.update((label+k,v) for k,v in present_times(p).items())
        cb = callback_times(f,warp.get(f.id),batches,callback_by_key)
        if cb:
            flags['callback'] = True
            ns.update(cb)
        ns.update(pose_to_present=shown-f.sample,ready_to_latch=f.latch-f.ready,
                  latch_to_present=shown-f.latch)
        flags['previous_deferred'] = f.id-1 in deferred
        if f.id in stats:
            flags['window_timeout'] = stats[f.id].get('timeout',0)>0
            flags['window_busy'] = stats[f.id].get('busy',0)>0
        if flags.get('ticket'):
            ticket_pairs.add(flags['producer_pair'])
        group = 'normal'
        if missing:
            group = 'consecutive_commits'
            if cut:
                ns.update(ready_minus_commit=f.ready-cut,swap_minus_commit=f.swap-cut,
                          pose_to_commit=cut-f.sample)
                ix = bisect_left(stages['latchBuffers'],cut)
                if ix < len(stages['latchBuffers']) and stages['latchBuffers'][ix] < commits[j]:
                    ns['ready_minus_latch_group'] = f.ready-stages['latchBuffers'][ix]
                group = ('pending' if f.swap <= cut < f.ready else
                         'ready' if max(f.swap,f.ready) <= cut else 'swap_not_returned')
                others = [by_id.get(k) for k in range(old.id+1,f.id)]
                flags['prior_ready'] = any(g and g.status == 0 and 0 < g.ready <= cut and g.swap <= cut
                                           for g in others)
                flags['pending_at_latch_group'] = ns.get('ready_minus_latch_group',0)>0
                flags['prior_unknown'] = any(not g or g.status or g.ready <= 0 for g in others)
            detail.append(dict(post=f.id,pair=f.pair,missing=missing,intervening=j-i-1,
                               group=group,flags=flags,ms={k:ms(v) for k,v in ns.items()}))
        observed[f.id] = group
        subgroups = [group]
        if flags.get('after_producer'):
            subgroups.append(group+'_producer')
            if flags.get('same_app_slot'):
                subgroups.append(group+'_same_slot')
        for kind in subgroups:
            groups[kind]['intervals'] += 1
            groups[kind].update(k for k,v in flags.items() if v is True)
            for k,v in ns.items():
                samples[kind][k].append(v)
    if not counts['intervals']:
        raise ValueError('no consecutive covered intervals')
    counts['tickets_matched_to_presented_warp'] = len(ticket_pairs)
    cohort = ticket_summary(events,frames,phase,deferred,pairs,warp,batches,observed,presents) if events else None
    return dict(counts=counts,presents=present_stats,callbacks=callback_stats,tickets=cohort,groups={g:dict(counts=groups[g],
                ms={k:distribution(v) for k,v in data.items()}) for g,data in samples.items()},gaps=detail)


def read(path):
    if path.suffix == '.gz':
        with gzip.open(path,'rb') as f:
            return f.read()
    return path.read_bytes()


def load(log,timeline,trace,stats,index):
    raw = read(trace)
    status = read(stats).decode()
    ok = stream_info(status,index,len(raw))
    return analyze(read(log).decode(errors='replace'),read(timeline).decode(),raw.decode(errors='replace'),ok,status,index)


def archive(p):
    def find(pattern):
        path, = set(p.glob(pattern)) | set(p.glob(pattern+'.gz'))
        return path
    trace = find('trace[0-9]*')
    return load(find(p.name+'.log'),find('timeline-'+p.name),trace,p.parent/'trace-log',int(trace.stem[5:]))


if __name__ == '__main__':
    cli = argparse.ArgumentParser(description=__doc__)
    cli.add_argument('archive',type=Path,nargs='*')
    cli.add_argument('--inputs',nargs=5,metavar=('LOG','TIMELINE','TRACE','TRACE_LOG','INDEX'))
    args = cli.parse_args()
    if args.inputs:
        if args.archive:
            cli.error('choose archive directories or explicit inputs')
        result = load(*map(Path,args.inputs[:4]),int(args.inputs[4]))
    elif not args.archive:
        cli.error('supply capture directory or explicit inputs')
    else:
        result = {str(p.parent.name+'/'+p.name):archive(p) for p in args.archive}
    print(json.dumps(result,indent=2))
