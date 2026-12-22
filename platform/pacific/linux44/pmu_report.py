#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""Read private Pacific PMU collector stdout. No root or Android tools needed."""
import argparse
import json
import re
from itertools import combinations
from pathlib import Path

FIELDS = ('cycles','insns','branch_misses','branch_predictions','l1d_refill',
          'l1d_access','l1i_refill','branches')
TICKS = ('minflt','majflt','ut','st')


def decode(s):
    for token in s.split():
        k, v = token.split('=', 1)
        if not k or not v:
            raise ValueError('empty field')
        yield k, v


def records(text):
    lines = None
    for entry in text.splitlines():
        if not entry.startswith('PMU '):
            continue
        _, kind, data = entry.split(' ', 2)
        row = dict(decode(data))
        if kind=='fault' and len(row)!=len(data.split()):
            raise ValueError('duplicate fault field')
        if kind in ('watch','lease') and lines is None:
            continue
        if kind == 'begin':
            if lines is not None:
                raise ValueError('overlapping PMU captures')
            lines = {}
        if lines is None:
            raise ValueError('orphan PMU row')
        lines.setdefault(kind, []).append(row)
        if kind == 'end':
            if lines['begin'][0]['app'] != row['app']:
                raise ValueError('capture identity changed')
            yield lines
            lines = None
    if lines is not None:
        raise ValueError('incomplete PMU capture')


def event(row, key):
    value, run, enabled = map(int, row[key].split('/'))
    if not 0 < run <= enabled or value < 0:
        raise ValueError('invalid perf read')
    return value, run, enabled


def cpu_data(tasks):
    totals = {}
    for key in FIELDS:
        rows = [event(t, key) for t in tasks if key in t]
        if not rows:
            continue
        raw, run, enabled = map(sum, zip(*rows))
        totals[key] = dict(raw=raw, scaled=round(sum(v * e / r for v,r,e in rows)),
                           coverage=round(run / enabled,6), n=len(rows))
    return totals


def ratio(d, num, den):
    if d.get(den) and num in d:
        return round(d[num]*100/d[den], 4)


# Match fault-sites.h. Do not accept paths, raw addresses or arbitrary names.
MODULES = {
    'libc.so', 'vulkan.msm8996.so', 'libprism.so', 'libpacificxr.so',
    'libGLESv2_adreno.so', 'libEGL_adreno.so', 'libart.so', 'libvulkan.so',
    'libopenxr_loader.so', 'libandroid_runtime.so', 'libGLESv2.so', 'linker64',
    'libstagefright.so', 'libstagefright_foundation.so', 'libart-compiler.so', 'libmedia.so'
}
AREAS = {'unknown','kgsl-3d0','anon','file','dmabuf'}
FAULT_FIELDS = {'pid','tid','ns','cpu','major'}


def location(text):
    if text=='unknown':
        return text
    module, _, offset = text.partition('+')
    if module not in MODULES or not re.fullmatch('[0-9a-f]{1,8}',offset):
        raise ValueError('invalid fault site')
    return text


def faults(lines, results):
    if 'streams' not in lines:
        return
    if len(lines['streams']) != 1 or len(lines.get('rings', [])) != 1:
        raise ValueError('missing fault ring status')
    status = {k:int(v) for name in ('streams','rings') for k,v in lines[name][0].items()}
    when = results['timing']
    workers = {(t['pid'],int(task['tid'])):key for key,t in results['targets'].items()
               for task in lines.get('task',[]) if task['target']==key}
    if status['requested'] != 2*len(workers):
        raise ValueError('fault stream count changed')
    seen = {key:[0,0] for key in results['targets']}
    events = []
    for row in lines.get('fault',[]):
        if not FAULT_FIELDS.issubset(row):
            raise ValueError('missing fault field')
        event = {k:int(row[k]) for k in FAULT_FIELDS}
        extra = set(row)-FAULT_FIELDS
        owner = workers.get((event['pid'],event['tid']))
        if owner is None or event['major'] not in (0,1):
            raise ValueError('unknown fault source')
        if extra:
            if (owner!=results['app'] or extra!={'pc','lr','area'} or
                    row['area'] not in AREAS):
                raise ValueError('invalid fault site fields')
            event.update(pc=location(row['pc']),lr=location(row['lr']),area=row['area'])
        if not when['first_ns'] <= event['ns'] < when['last_ns']:
            raise ValueError('fault outside collection window')
        seen[owner][event['major']] += 1
        events.append(event)
    if status['records'] < len(events):
        raise ValueError('fault count exceeds records')
    results['faults'] = sorted(events,key=lambda row:row['ns'])
    results['streams'] = status
    problems = {k:status[k] for k in ('lost','bad','throttle','failed','skipped') if status[k]}
    if problems:
        results['warnings']['fault_stream'] = problems
    for key,t in results['targets'].items():
        t['sampled_minor'],t['sampled_major'] = seen[key]
        if (t.get('minflt'),t.get('majflt')) != tuple(seen[key]):
            results['warnings']['fault_delta_'+key] = seen[key]


def suspect_gpu(totals, gpu, warnings):
    # Heuristic only. A530 can report the same activity in distinct slots.
    # Require at least three active seconds and compare every tick.
    suspect = set()
    for prefixes in [('ras_',),('uche_',),('tp_',),('sp_','fs_','gpr_','lm_'),
                     ('gmem_','color_')]:
        keys = [k for k in totals if k.startswith(prefixes)]
        for a,b in combinations(keys,2):
            pairs = [(int(t[a]),int(t[b])) for t in gpu]
            if sum(max(x,y)>=1000 for x,y in pairs) >= 3 and all(
                    abs(x-y)*1000 <= max(x,y) for x,y in pairs):
                warnings.setdefault('gpu_lockstep',[]).append([a,b])
                suspect.update([a,b])
    for sub,whole in [('sp_ic_miss','sp_ic_req'), ('tp_l1_miss','tp_l1_req'),
                      ('color_hit','color_blocks'), ('ras_full_8x4','ras_8x4'),
                      ('ras_full_super','ras_super_tiles')]:
        if sub in totals and whole in totals and totals[sub] > totals[whole]:
            warnings.setdefault('gpu_order',[]).append([sub,whole])
            suspect.update([sub,whole])
    return {key:totals.pop(key) for key in sorted(suspect)}


def report(lines):
    meta = lines['begin'][0]
    app, seconds = meta['app'], int(meta['seconds'])
    results = dict(app=app, seconds=seconds, uid=int(meta['uid']),
                   warnings={k: lines[k] for k in ('missing','gpu_open','gpu_unavailable',
                                                   'open','release','gpu_error') if k in lines})
    if lines['end'][0].get('missing'):
        return {**results, 'missing': True}
    if 'lease' in lines:
        results['lease'] = lines['lease']
        if any(int(row.get('errors',0)) for row in lines['lease']):
            results['warnings']['release_held'] = True
    timing = {k:int(v) for k,v in lines['timing'][0].items()}
    if not (timing['start_ns']<=timing['first_ns']<timing['last_ns']<=timing['stop_ns']):
        raise ValueError('invalid PMU timestamp order')
    elapsed = (timing['last_ns']-timing['first_ns'])/1e9
    if elapsed <= 0:
        raise ValueError('invalid elapsed time')
    results.update(timing=timing, elapsed=elapsed)
    ticks = list(range(1, seconds+1))
    gpu = lines.get('gpu', [])
    if [int(t['tick']) for t in gpu] != ticks:
        raise ValueError('incomplete GPU tick sequence')
    ns = [timing['first_ns']] + [int(t['ns']) for t in gpu]
    if ns[-1]!=timing['last_ns'] or any(a>=b for a,b in zip(ns,ns[1:])):
        raise ValueError('invalid tick timestamps')
    if not all(int(t['ok']) for t in gpu):
        results['warnings']['gpu_read'] = [t['tick'] for t in gpu if not int(t['ok'])]
    else:
        fields = set.intersection(*map(set, gpu)) - {'tick','ns','ok'}
        partial = set.union(*map(set, gpu)) - fields - {'tick','ns','ok'}
        if partial:
            results['warnings']['non_monotonic_or_missing'] = sorted(partial)
        totals = {key:sum(int(t[key]) for t in gpu) for key in sorted(fields)}
        results['suspect_gpu'] = suspect_gpu(totals,gpu,results['warnings'])
        results['gpu'] = totals
        results['gpu_rates_per_s'] = {k:round(v/elapsed,2) for k,v in totals.items()}
        results['tp_miss_pct'] = ratio(totals,'tp_l1_miss','tp_l1_req')
        results['sp_ic_miss_pct'] = ratio(totals,'sp_ic_miss','sp_ic_req')
    targets = results['targets'] = {}
    for attached in lines.get('attach', []):
        target = attached['target']
        procs = [p for p in lines.get('proc', []) if p['target']==target]
        tasks = [t for t in lines.get('task', []) if t['target']==target]
        if len(tasks) != int(attached['tids']) or len(set(t['tid'] for t in tasks)) != len(tasks):
            raise ValueError('task rows missing or duplicated')
        if target in targets:
            raise ValueError('duplicate attachment')
        d = targets[target] = dict(pid=int(attached['pid']), tids=len(tasks),
                                    omitted=int(attached['omitted']),
                                    exited=sum('stat_invalid' in t for t in tasks))
        if d['omitted']:
            results['warnings']['omitted_'+target] = d['omitted']
        if [int(p['tick']) for p in procs] == ticks:
            d.update({key:sum(int(p[key]) for p in procs) for key in TICKS})
        else:
            results['warnings']['partial_'+target] = [p['tick'] for p in procs]
        d['cpu'] = cpu_data(tasks)
        # Some active tasks can return a partial set of hardware counters.
        # Do not silently mix a subset of instructions with all task cycles.
        for field in tuple(d['cpu']):
            missing = [int(t['tid']) for t in tasks if field not in t and
                       (any(k in t for k in FIELDS) or int(t.get('ut',0))>0)]
            if missing:
                results['warnings'].setdefault('partial_events_'+target,{})[field]=missing
                d.setdefault('partial_cpu',{})[field] = d['cpu'].pop(field)
        if (d.get('ut',0) or d.get('st',0)) and not d['cpu']:
            results['warnings']['no_perf_'+target] = True
        d['task'] = [dict(tid=int(t['tid']),comm=t['comm'],
                          **{k:int(t[k]) for k in TICKS if k in t}, cpu=cpu_data([t]))
                     for t in tasks if any(k in t for k in FIELDS) or
                     any(int(t.get(k,0)) for k in TICKS)]
        d['task'].sort(key=lambda t:-t['cpu'].get('cycles', {}).get('scaled',0))
    faults(lines,results)
    return results


def short(r):
    print(r['app'], 'absent' if r.get('missing') else f"{r['elapsed']:.4f} s",
          'warnings', ','.join(r['warnings']) or 'none')
    for k,d in r.get('targets',{}).items():
        print(f"  {k} minor={d.get('minflt','?')} major={d.get('majflt','?')}",
              'samples='+str(d.get('sampled_minor','?'))+'/'+str(d.get('sampled_major','?')),
              *(f"{e}={v['scaled']}@{100*v['coverage']:.2f}%" for e,v in d['cpu'].items()))
    if 'gpu' in r:
        print('  GPU window',*(f"{k}={v}" for k,v in r['gpu'].items()))
        print('  GPU TP/IC miss %',r['tp_miss_pct'],r['sp_ic_miss_pct'])


if __name__ == '__main__':
    cli = argparse.ArgumentParser(description=__doc__)
    cli.add_argument('logs',type=Path,nargs='+')
    cli.add_argument('--json',action='store_true')
    args = cli.parse_args()
    reports = []
    for path in args.logs:
        parsed = list(records(path.read_text(errors='replace')))
        if not parsed:
            raise SystemExit('No collector records in '+str(path))
        for capture in parsed:
            results = report(capture)
            reports.append(dict(source=str(path),**results))
            if not args.json:
                short(results)
    if args.json:
        print(json.dumps(reports,indent=2))
