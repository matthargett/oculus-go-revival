# SPDX-License-Identifier: GPL-3.0-only
"""Read SurfaceFlinger transaction decisions and exact displayed Prism timestamps."""
from argparse import ArgumentParser
from bisect import bisect_left
from collections import Counter, defaultdict
from pathlib import Path
import re, json

from deadlines import EVENT, stream_info, trace_data
from fence import exact, read
from history import SCAN, distribution, intervals, read_history


PRISM = r'org\.gorevival\.xr14\.\w+/org\.gorevival\.xr14\.PrismSurface#\d+'
TRY = 'fence unsignaled try allowLatchUnsignaled '
DENY = 'fence unsignaled '
REASON = ('shouldLatchUnsignaled: ', 'isSimpleBufferUpdate: ')
TIMELINE = {'not current desiredPresentTime:': 'future', '!isVsyncValid ': 'invalid_vsync',
            'frameIsEarly ': 'early_frame'}
TARGET = {'hasPendingBuffer ': 'backpressure', 'NotReadyBarrier ': 'barrier',
          'DeleteStaleBuffer ': 'stale'}


def reason(name):
    # Use fixed classifications, without arbitrary trace strings or layer names.
    m = re.fullmatch(r'isSimpleBufferUpdate: false \[has denied flags (0x[\da-fA-F]{1,16})\]', name)
    if m:
        return 'denied_' + hex(int(m[1], 16))
    m = re.fullmatch(r'isSimpleBufferUpdate: false \[(e\w+) changed\]', name)
    if m:
        return 'changed_' + m[1]
    for token, label in [('isVsyncConfigEarly','early_mode'), ('not first transaction','not_first'),
                         ('numStates=', 'multiple_states'), ('::Disabled','disabled'),
                         ('missing required flags', 'missing_buffer')]:
        if token in name:
            return label
    return 'unclassified'


def decisions(trace, layer, commits):
    """Attribute a cause only to an adjacent reason and named rejection on the SF leader."""
    ids = set(re.findall(r'^\s*surfaceflinger-(\d+)\s+\[.*tracing_mark_write: B\|\1\|commit \d+$',
                         trace, re.M))
    if len(ids) != 1:
        raise ValueError('expected one SurfaceFlinger leader')
    tid, = ids
    records, reasons, seen = defaultdict(Counter), Counter(), Counter()
    index = -1
    prior = None
    for line in trace.splitlines():
        if 'tracing_mark_write:' not in line:
            continue
        event = EVENT.match(line)
        if not event or event[1] not in ('surfaceflinger','<...>') or event[2] != tid:
            continue
        kind, pid, name = (event[6].split('|', 2) + ['',''])[:3]
        if pid != tid or kind not in ('I', 'B'):
            continue
        stamp = int(event[3])*10**9 + int(event[4].ljust(9, '0'))
        prev, prior = prior, None
        if kind == 'B' and re.fullmatch(r'commit \d+', name):
            index += 1
            if stamp != commits[index]:
                raise ValueError('commit order mismatch')
        if index < 0:
            continue
        if kind == 'I' and name.startswith(REASON):
            prior = reason(name)
            continue
        if kind != 'B':
            continue
        attr = None
        if name == TRY + layer:
            attr = 'candidate'
        elif name == DENY + layer:
            attr = prev or 'reject_without_cause'
            reasons[attr] += 1
        elif name == 'fence unsignaled':
            # QPR1 emits this only if ANOTHER transaction is already being applied.
            attr = 'global_veto'
        elif name.startswith(TRY):
            attr = 'other_candidate'
        elif name.startswith(DENY):
            attr = 'other_rejection'
        else:
            for prefix, label in TIMELINE.items():
                if name.startswith(prefix):
                    attr = 'global_' + label
            for prefix, label in TARGET.items():
                if name == prefix+layer or name.startswith(prefix+layer+' '):
                    attr = label
        if attr:
            records[index][attr] += 1
            seen[attr] += 1
    if index+1 != len(commits):
        raise ValueError('missing commit')
    return records, reasons, seen


def analyze(trace, log=None, timeline=None, streamed=False):
    if (log is None) != (timeline is None):
        raise ValueError('need both log and timeline')
    names = set(re.findall(r'^\s*\S+-\d+\s+\[.*tracing_mark_write: I\|\d+\|latchBuffer ('+
                           PRISM+r') - \d+$',trace,re.M))
    if len(names) != 1:
        raise ValueError('expected one latched Prism layer')
    name, = names
    commits, latch, _, _, stage, _ = trace_data(trace, name, streamed)
    records, reasons, tags = decisions(trace,name,commits)
    labeled = {i for i, rec in records.items() if rec['candidate']}
    pressured = {i for i, rec in records.items() if rec['backpressure']}
    target = {i for i,_ in latch.values()}
    out = dict(backpressure_commits=len(pressured),
               backpressure_and_target_latch=len(pressured & target),
               commits=len(commits), target_latch_markers=len(latch), markers=tags,
               target_rejections=reasons, target_candidate_commits=len(labeled),
               candidate_and_global_veto=len([i for i in labeled if records[i]['global_veto']]),
               candidate_and_target_latch=len(labeled & target))
    if log is None:
        return out
    if set(re.findall(r'^(?:LAYER=)?('+PRISM+r')$',timeline,re.M)) != names:
        raise ValueError('timeline layer disagrees with trace')
    hist = read_history(log)
    layer = intervals(timeline)
    rows = exact(hist,layer,commits,latch,stage['latchBuffers'])
    good = [r for r in rows if r]
    if not good:
        raise ValueError('no joined posts')
    ready = {f.ready:f for f in hist if not f.status and min(f.latch,f.ready)>0}
    allrows = [(p, ready[r]) for p,d,r in layer if r in ready and ready[r].present in (-2,-1,0,p)]
    before = [(f,i) for p,f,i in good if f.latch < f.ready]
    out.update(layer_rows=len(layer), native_matched=len(allrows),
               native_latch_before_ready=sum(f.latch < f.ready for p,f in allrows),
               trace_matched=len(good), traced_latch_before_ready=len(before),
               candidate_and_native_latch_before_ready=sum(i in labeled for f,i in before),
               latch_to_ready_ms=distribution(f.ready-f.latch for f,i in before))
    # A ready successor is an opportunity measure. Its identity is not
    # encoded in hasPendingBuffer. The producer can finish before, during
    # or after commit, and more than one successor can be waiting.
    by_id = {f.id:f for f in hist}
    window = Counter()
    for p, f, i in good:
        if i not in pressured:
            continue
        window['displayed'] += 1
        nxt = by_id.get(f.id+1)
        if not nxt or nxt.status or min(nxt.ready,nxt.swap) <= 0:
            window['unknown_next'] += 1
            continue
        if nxt.swap > commits[i]:
            window['swap_after_commit'] += 1
            continue
        window['swap_by_commit'] += 1
        if nxt.ready <= commits[i]:
            window['ready_by_commit'] += 1
            window['ready_same_pair' if nxt.pair==f.pair else 'ready_new_pair'] += 1
        elif nxt.ready <= f.latch:
            window['ready_during_commit'] += 1
        else:
            window['pending_at_native_latch'] += 1
    out['pressured_successor'] = window
    # A transaction decision has no post ID. Join it to the intervening
    # commit, never directly to the eventual post's acquire fence.
    gaps = []
    for a,b in zip(rows,rows[1:]):
        if not a or not b:
            continue
        start, old, i = a
        shown, f, j = b
        missing = round((shown-start)/SCAN)-1
        if missing <= 0:
            continue
        gap = dict(post=f.id, missing=missing, intervening=j-i-1)
        if j>i+1:
            cut = commits[j-1]
            gap.update(last_intervening=records.get(j-1,{}), pending=f.swap<=cut<f.ready,
                       post_delta=f.id-old.id, ready_minus_commit_ms=round((f.ready-cut)/1e6,3))
            entry = stage['latchBuffers']
            idx = bisect_left(entry,cut)
            if idx < len(entry) and entry[idx] < commits[j]:
                gap['ready_minus_latch_group_ms'] = round((f.ready-entry[idx])/1e6,3)
            if j==i+2 and missing==1 and f.id==old.id+1:
                # There is no hardware presentation marker for the omitted scan.
                gap['estimated_slot_minus_ready_ms'] = round((start+SCAN-f.ready)/1e6,3)
        gaps.append(gap)
    out['gaps'] = gaps
    return out


def load(trace, log=None, timeline=None, metadata=None, index=None):
    raw = read(trace)
    streamed = metadata is not None and stream_info(read(metadata).decode(),index,len(raw))
    if log is None:
        return analyze(raw.decode(errors='replace'),streamed=streamed)
    return analyze(raw.decode(errors='replace'),read(log).decode(errors='replace'),
                   read(timeline).decode(),streamed)


def archive(p):
    def find(pattern):
        f, = set(p.glob(pattern)) | set(p.glob(pattern+'.gz'))
        return f
    trace = find('trace[1-9]')
    meta = p.parent/'trace-log'
    idx = int(trace.stem[5:])
    return load(trace,find(p.name+'.log'),find('timeline-'+p.name),
                meta if meta.exists() and 'truncated=' in meta.read_text() else None,idx)


if __name__ == '__main__':
    cli = ArgumentParser(description=__doc__)
    cli.add_argument('--trace',type=Path,help='unfiltered ftrace file with header')
    cli.add_argument('--inputs',nargs=5,metavar=('LOG','TIMELINE','TRACE','TRACE_LOG','INDEX'))
    cli.add_argument('archives',nargs='*',type=Path)
    args = cli.parse_args()
    if sum(map(bool,(args.archives,args.trace,args.inputs))) != 1:
        cli.error('choose archive directories, --inputs or --trace')
    if args.trace:
        result = load(args.trace)
    elif args.inputs:
        log,timeline,trace,meta,index = args.inputs
        result = load(Path(trace), Path(log), Path(timeline), Path(meta), int(index))
    else:
        result = [archive(d) for d in args.archives]
    print(json.dumps(result,indent=2))
