#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Join physical KGSL batches to a single Monado queue call, without task-name guesses."""
import argparse
from bisect import bisect_left, bisect_right
from collections import Counter, defaultdict, namedtuple
import json
from pathlib import Path
import re

from client import parse_calls
from deadline import ms
from missed import report as misses
from stages import classify, stages
from timing import read_log


Job = namedtuple('Job', 'ctx seq prio tid queued submitted retired ticks local_ns start stop ring inflight')


def tick_ns(ticks):
    # RBBM always-on counter at 19.2 MHz while active.
    return round(ticks*625/12)


def timestamp(stamp):
    if not re.fullmatch(r'\d+\.\d{1,9}', stamp):
        raise ValueError('bad ftrace time')
    sec, sub = stamp.split('.')
    return int(sec)*10**9+int(sub.ljust(9,'0'))


def jobs(text):
    if re.search(r'LOST \d+ EVENTS|trace=(?:lost|full)|sf=malformed|unavailable kgsl/adreno_',text):
        raise ValueError('incomplete KGSL trace')
    groups = defaultdict(dict)
    counts = Counter()
    for line in text.splitlines():
        if not line.startswith(('KQ ','KS ','KR ')):
            continue
        kind, stamp, *fields = line.split()
        key = kind[1]
        ctx, seq, priority, *tail = map(int, fields)
        if len(tail) != (2 if key=='Q' else 4) or min(ctx,seq,priority,*tail)<0:
            raise ValueError('invalid batch record')
        if not seq:
            counts['dependency_rows'] += 1
            continue
        # Context IDs can be recycled after activity teardown. Priority is
        # fixed for a context lifetime and present on all three markers.
        batch = groups[ctx,seq,priority]
        if key in batch:
            raise ValueError('duplicate batch marker')
        batch[key] = (timestamp(stamp),priority,*tail)
    out=[]
    for (ctx,seq,_), d in groups.items():
        if len(d)!=3:
            counts['partial']+=1
            continue
        q,p,tid,depth = d['Q']
        s,sp,ticks,local_us,ring,flight = d['S']
        r,rp,start,stop,rr,recovered = d['R']
        if not (0<q<=s<=r and p==sp==rp and ring==rr) or recovered:
            counts['recovered_or_inconsistent']+=1
            continue
        if not (0<ticks<=start<stop and tick_ns(stop-ticks)<=r-q+100000):
            counts['invalid_clock']+=1
            continue
        out.append(Job(ctx,seq,p,tid,q,s,r,ticks,local_us*1000,start,stop,ring,flight))
    if not out:
        raise ValueError('no usable KGSL batches')
    return sorted(out,key=lambda j:j.queued),dict(counts)


def pick_warps(calls,batches):
    """One fixed (context, issuing TID) must dominate all instrumented queue calls."""
    queued = [j.queued for j in batches]
    hits = {}
    votes = Counter()
    for i,(lo,hi) in calls.items():
        # ftrace samples have microsecond granularity.
        a,b=bisect_left(queued,lo-1000),bisect_right(queued,hi+1000)
        candidates=batches[a:b]
        hits[i]=candidates
        votes.update({(j.ctx,j.tid) for j in candidates})
    ranked=votes.most_common()
    if not ranked or ranked[0][1]<0.8*len(calls) or len(ranked)>1 and ranked[1][1]*2>=ranked[0][1]:
        raise ValueError('no single dominant context and issuer in the queue calls')
    winner=ranked[0][0]
    warps={}
    for i,batch in hits.items():
        matches=[j for j in batch if (j.ctx,j.tid)==winner]
        if len(matches)==1:
            warps[i]=matches[0]
    if len(set(warps.values())) != len(warps):
        raise ValueError('ambiguous matched batch')
    return winner,warps


def union(spans):
    result=cursor=0
    for lo,hi in sorted(spans):
        result+=max(0,hi-max(lo,cursor))
        cursor=max(cursor,hi)
    return result


def resident(job, candidates, producers):
    """Intersect GPU elapsed intervals in one active hardware clock epoch."""
    all_spans,app_spans,contexts=[],[],set()
    ambiguous=0
    overlap_batches=[]
    for x in candidates:
        if x is job or x.retired<job.queued or x.queued>job.retired:
            continue
        lo,hi=max(x.start,job.ticks),min(x.stop,job.start)
        if lo>=hi:
            continue
        # Do not join across a stopped/reset clock or an untrusted pair.
        if abs(tick_ns(job.ticks-x.ticks)-(job.local_ns-x.local_ns)) > 100000:
            ambiguous+=1
            continue
        all_spans.append((lo,hi))
        contexts.add(x.ctx)
        if x.tid in producers:
            app_spans.append((lo,hi))
            overlap_batches.append(dict(context=x.ctx,sequence=x.seq,priority=x.prio,ring=x.ring,
                                        queue_lead_ns=job.queued-x.queued,
                                        submitted_lead_ns=job.submitted-x.submitted,
                                        elapsed_ns=tick_ns(x.stop-x.start)))
    return dict(overlap_ns=tick_ns(union(all_spans)), producer_overlap_ns=tick_ns(union(app_spans)),
                other_contexts=sorted(contexts), producer_batches=overlap_batches, ambiguous_clock_pairs=ambiguous)


def decompose(w, z, acquired, j):
    host=w.submit+sum(z.wall[8:10])
    elapsed=tick_ns(j.stop-j.start)
    ring=tick_ns(j.start-j.ticks)
    # Signed terms sum to acquire - W.submit - W.gpu. The timestamp
    # pair is taken inside the dispatcher before the submit tracepoint.
    # The last two terms can be negative from overlap or signal ordering.
    terms=dict(before_kgsl=j.queued-w.submit, dispatch=j.submitted-j.queued,
               ring=ring, batch_minus_warp=elapsed-w.gpu,
               retirement_residual=j.retired-j.submitted-ring-elapsed,
               acquire_minus_retire=acquired-j.retired)
    residual=acquired-w.submit-w.gpu
    if sum(terms.values())!=residual:
        raise ValueError('inconsistent residual')
    return dict(sequence=j.seq, priority=j.prio, ring=j.ring, inflight=j.inflight, queued_ns=j.queued,
                host_return_ns=host, queue_return_minus_kgsl_ns=host-j.queued,
                submit_minus_pair_clock_ns=j.submitted-j.local_ns,
                warp_ns=w.gpu, batch_ns=elapsed, residual_ns=residual, terms_ns=terms)


def report(log,sf,pulse):
    accounting=misses(log,sf)
    events={x['system']:x for x in accounting['events']}
    window=re.findall(r'\bDirectAHB window=(\d+),(\d+)', log)
    if len(window)!=1:
        raise ValueError('one DirectAHB window required')
    a,b=map(int,window[0])
    g,_,_=read_log(log)
    rows={w.system:w for w in g[0][2] if w.ok and w.source>0 and w.layers and w.warp and a<=w.pose<=b}
    shown,dropped,_=classify(rows,sf)
    stage=stages(log)
    calls={}
    for i,w in rows.items():
        z=stage.get(w.pose)
        if not z:
            continue
        if z.system!=i or sum(z.wall[:8])!=w.submit-w.pose or sum(z.wall[8:])!=w.queued-w.submit:
            raise ValueError('invalid Z companion')
        start=w.submit+z.wall[8]
        calls[i]=(start,start+z.wall[9])
    streams,_=parse_calls(log)
    producers={tid for pid,tid in streams}
    batches,skips=jobs(pulse)
    key,warps=pick_warps(calls,batches)
    if key[1] in producers:
        raise ValueError('ambiguous producer and compositor')
    aggregate=defaultdict(list)
    order=[x.queued for x in batches]
    earliest=[0]
    for x in batches:
        earliest.append(max(earliest[-1],x.retired))
    for i,j in warps.items():
        w=rows[i]
        ready=shown[i].ready if i in shown else w.acquire
        if (i not in shown and w.status) or not w.submit<=ready<2**62 or not 0<w.gpu<=w.done-w.submit:
            continue
        result=decompose(w,stage[w.pose],ready,j)
        left=max(0,bisect_left(earliest,j.queued)-1)
        right=bisect_right(order,j.retired)
        result.update(resident(j,batches[left:right],producers))
        if i in events:
            bucket=events[i]['bucket']
            events[i]['batch']=result
        elif i in shown:
            bucket='ordinary'
        elif i in dropped:
            bucket='other_drop'
        else:
            continue
        aggregate[bucket].append(result)
    summary={}
    for bucket,items in aggregate.items():
        summary[bucket]=dict(count=len(items),
                  terms_ms={k:ms(x['terms_ns'][k] for x in items) for k in items[0]['terms_ns']},
                  residual_ms=ms(x['residual_ns'] for x in items),
                  pair_delta_ms=ms(x['submit_minus_pair_clock_ns'] for x in items),
                  ring_overlap_ms=ms(x['overlap_ns']for x in items),
                  producer_overlap_ms=ms(x['producer_overlap_ns']for x in items),
                  with_producer_overlap=sum(x['producer_overlap_ns']>0 for x in items),
                  ambiguous_clock_pairs=sum(x['ambiguous_clock_pairs']for x in items))
    return dict(context=key[0],issuer=key[1],producers=sorted(producers), measured=len(rows),
                calls=len(calls),matched=len(warps),excluded=skips,
                uncovered_first=[i for i,x in events.items() if 'batch' not in x],
                summary=summary,events=list(events.values()))


if __name__=='__main__':
    p=argparse.ArgumentParser(description=__doc__)
    p.add_argument('log',type=Path)
    p.add_argument('sf',type=Path)
    p.add_argument('pulse',type=Path)
    args=p.parse_args()
    print(json.dumps(report(args.log.read_text(errors='replace'),args.sf.read_text(),
                            args.pulse.read_text(errors='replace')),indent=2))
