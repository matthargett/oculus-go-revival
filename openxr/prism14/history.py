# SPDX-License-Identifier: GPL-3.0-only
"""Join XR_HISTORY to a focused SurfaceFlinger trace with exact acquire fences."""
import argparse
from collections import Counter, namedtuple
import json
import math
from pathlib import Path
import re
from statistics import median

Frame = namedtuple('Frame', 'id pair publish begin sample swap deadline latency status request ready latch first last gpu present dequeue release')
SCAN = 13_903_800

def distribution(values):
    values = sorted(values)
    if not values:
        return None
    return [round(t / 1e6, 3) for t in (median(values), values[math.ceil(.95*len(values))-1], values[-1])]

def read_history(log):
    lines = log.split('Prism eye=')[-1].splitlines()
    frames = [Frame(*map(int, line.split()[3:])) for line in lines if line.startswith('PacificXR XR_HISTORY row ')]
    if not frames or any(a.id >= b.id or a.pair > b.pair for a,b in zip(frames, frames[1:])):
        raise ValueError('expected one ordered window producer')
    return frames

def intervals(text, *, activity=None):
    windows = re.findall(r'^SF_BEGIN\n(.*?)^SF_END$', text, re.M|re.S)
    if not windows or len(windows)!=text.count('SF_BEGIN'):
        raise ValueError('incomplete surface trace')
    if activity is None:
        layer = set(re.findall(r'^(?:LAYER=)?(org\.gorevival\.xr14\.[^\s]+PrismSurface#\d+)$',text,re.M))
        if len(layer)!=1:
            raise ValueError('expected one Prism layer')
    else:
        # A NativeActivity can have several child surfaces. Require an
        # exact component and the same layer ID in every queried window.
        child = re.escape('SurfaceView['+activity+'](BLAST)#')
        names = re.findall(r'^LAYER=('+child+r'\d+)\nSF_BEGIN$', text, re.M)
        if len(names)!=len(windows) or len(set(names))!=1:
            raise ValueError('expected one activity child layer')
    records = {}
    previous = set()
    for window in windows:
        current = set()
        for line in window.splitlines():
            if not re.fullmatch(r'\d+[ \t]+\d+[ \t]+\d+\s*',line):
                continue
            d,p,r = map(int,line.split())
            if 0<d<=p<2**62 and 0<r<2**62:
                if records.setdefault(p,(d,r)) != (d,r):
                    raise ValueError('conflicting presentation')
                current.add(p)
        if not current or (previous and not previous.intersection(current)):
            raise ValueError('lost trace coverage')
        previous = current
    return [(p,*records[p]) for p in sorted(records)]

def join(log,text, *, activity=None):
    history = read_history(log)
    sf = intervals(text,activity=activity)
    ready = {}
    for frame in history:
        if not frame.status and frame.ready>0:
            prior = ready.setdefault(frame.ready,frame)
            if prior != frame:
                raise ValueError('ambiguous ready fence')
    matched = [(p,d,ready[r]) for p,d,r in sf if r in ready and ready[r].present in (-2,-1,0,p)]
    if len(sf)!=len(matched):
        raise ValueError('missing or conflicting presentation evidence')
    if not matched:
        raise ValueError('no matching acquire fences')
    if any(a[2].id>=b[2].id for a,b in zip(matched,matched[1:])):
        raise ValueError('reordered frame IDs')
    first, last = matched[0][2].id, matched[-1][2].id
    timing = {}
    for dst,src in [('sample','publish'),('swap','sample'),('ready','sample'),('latch','ready'),('latch','request'),
                    ('latch','sample'),('first','latch'),('gpu','first'),('sf','gpu'),('sf','ready'),
                    ('sf','latch'),('sf','sample'),('sf','publish'),('sf','desired'),('desired','request')]:
        def stamp(tag,p,d,f):
            return p if tag=='sf' else d if tag=='desired' else getattr(f,tag)
        pairs = [(stamp(dst,*entry),stamp(src,*entry)) for entry in matched]
        timing[src+'_to_'+dst] = distribution(b-a for b,a in pairs if min(a,b)>0)
    # A repeated source with a new late pose is valid timewarp. Missing
    # presentation intervals, skipped producer IDs and stale poses differ.
    sources = set(f.pair for p,d,f in matched)
    ids = [f for f in history if first<=f.id<=last]
    gaps = [(p2-p1,b) for (p1,_,a),(p2,_,b) in zip(matched,matched[1:]) if p2-p1>1.5*SCAN]
    missed = sum(max(0,round((b[0]-a[0])/SCAN)-1) for a,b in zip(sf,sf[1:]))
    # The advisory deadline is sampled just after the swap. It can roll to
    # another period during a blocking swap. Do not treat it as a requested ID.
    valid=[f for p,d,f in matched if min(f.deadline,f.latch,f.sample,f.ready)>0]
    offsets=Counter(round((f.latch-f.deadline)/SCAN) for f in valid)
    first_ready=[]
    repeat_ready=[]
    for (_,_,a),(_,_,b) in zip(matched,matched[1:]):
        (repeat_ready if a.pair==b.pair else first_ready).append(b.ready-b.sample)
    result = dict(deadline_rows=len(valid), ready_by_next=sum(f.ready<=f.deadline for f in valid),
            latch_offset_ticks=dict(sorted(offsets.items())),
            new_ready_ms=distribution(first_ready),repeat_ready_ms=distribution(repeat_ready),
            deadline_slack_ms=distribution(f.deadline-f.ready for f in valid),
            layer_rows=len(sf), matched=len(matched), confirmed=sum(p==f.present for p,d,f in matched),
            worker_reported=len(ids),unreported_ids=last-first+1-len(ids),sources=len(sources),
            repeated=len(matched)-len(sources),unseen_pairs=max(sources)-min(sources)+1-len(sources),
            history_errors=sum(f.status!=0 for f in ids),missing_slots=missed,
            time_s=round((sf[-1][0]-sf[0][0])*1e-9,4),timing_ms=timing,
            valid_latches=sum(f.latch>0 for p,d,f in matched),
            pose_over_3_ticks=sum(p-f.sample>3*SCAN for p,d,f in matched),
            gap_count=len(gaps),gap_pose_ms=distribution(p-f.sample for (prev,_,a),(p,d,f) in zip(matched,matched[1:]) if p-prev>1.5*SCAN))
    return result, matched

def trace(text):
    match = re.search(r'entries-in-buffer/entries-written: (\d+)/(\d+)',text)
    if not match or match[1]!=match[2]:
        raise ValueError('missing trace header or per-CPU ring overwrite')
    counts = Counter()
    commits = []
    markers = {}
    for line in text.splitlines():
        hit = re.search(r'(\d+\.\d+): (\w+): (.*)$',line)
        if not hit:continue
        ts = round(float(hit[1])*1e9)
        event,detail = hit[2],hit[3]
        if event!='tracing_mark_write':
            counts[event]+=1
            continue
        fields = detail.split('|',2)
        if len(fields)!=3:continue
        typ,pid,name = fields
        if typ=='C' and name.endswith('|1') and name.startswith(('Prev','hasClientComposition')):
            counts[name.split()[0]]+=1
        if typ=='I' and name.startswith('latchBuffer ') and 'org.gorevival' in name:
            counts['latch']+=1
            m=re.search(r' - (\d+)$',name)
            if m and 'PrismSurface' in name:markers[int(m[1])]=ts
        if typ=='B' and name in ('drawLayers','presentAndGetReleaseFences','HwcPresentDisplay'):
            counts[name]+=1
        if typ=='B' and re.fullmatch(r'commit \d+',name):
            counts['commit']+=1
            commits.append(ts)
    return dict(events=int(match[1]),counts=dict(counts),commit_gap_ms=distribution(b-a for a,b in zip(commits,commits[1:]))),markers

if __name__=='__main__':
    cli=argparse.ArgumentParser(description=__doc__)
    cli.add_argument('directory',type=Path)
    cli.add_argument('--json',action='store_true')
    args=cli.parse_args()
    result={}
    for i,app in enumerate(('home','vulkan','gles','dawn','cinema'),1):
        data={}
        markers={}
        path=args.directory/f'trace{i}'
        if path.is_file():
            data['trace'],markers=trace(path.read_text(errors='replace'))
        path=args.directory/('timeline-'+app)
        if 1<i<5 and path.is_file():
            stats,matched=join((args.directory/(app+'.log')).read_text(errors='replace'),path.read_text())
            data.update(stats)
            differences=[abs(f.latch-markers[f.id]) for p,d,f in matched if f.id in markers and f.latch>0]
            data.update(trace_matches=len(differences),latch_mark_error_ms=distribution(differences))
        result[app]=data
        if not args.json and data:
            c=data.get('trace',{}).get('counts',{})
            print(app,'commit/pending/GPU/HWC/latch/mdp',*[c.get(x,0) for x in ('commit','PrevFramePending','PrevGpuFrameMissed','PrevHwcFrameMissed','latch','mdp_commit')])
            if 'matched' in data:
                print('SF/match/fence/IDs/pairs/repeats/unseen/late',*[data[x] for x in ('layer_rows','matched','confirmed','worker_reported','sources','repeated','unseen_pairs','pose_over_3_ticks')])
                print('sample→present, ready→latch, latch→present',*[data['timing_ms'][k] for k in ('sample_to_sf','ready_to_latch','latch_to_sf')])
    if args.json:print(json.dumps(result,indent=2))
