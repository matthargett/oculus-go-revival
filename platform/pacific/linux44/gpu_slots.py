#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""Compare KGSL software reservations, counter deltas and optional startup epochs."""
import argparse
from itertools import combinations
import json
from pathlib import Path
import re
from pmu_report import records

# LOW word offset of slot zero, count of consecutive 64-bit RBBM slots.
# Marlin drivers/gpu/msm/{a5xx_reg.h,adreno_a5xx.c}.
BLOCKS = {7:(0x400,4), 8:(0x408,8), 9:(0x418,8), 10:(0x428,12), 11:(0x440,8), 23:(0x450,2), 24:(0x3f0,4)}
STAMP = re.compile(r'\[\s*(\d+)\.(\d{1,9})\]\s+pacific-pc (cp|read)=(\d+) '
                   r'epoch=(\d+) pid=(\d+) (.*)$')


def observations(text):
    # Repeated dmesg snapshots from one boot. A duplicate must be identical.
    events = {}
    for line in text.splitlines():
        if 'pacific-pc ' not in line:
            continue
        fields = STAMP.search(line)
        if not fields:
            raise ValueError('malformed kernel measurement')
        sec,rem,kind,index,epoch,pid,data = fields.groups()
        if kind=='cp':
            hit=re.fullmatch(r'group=(\d+) slot=(\d+) id=(\d+) rc=(-?\d+)',data)
            if not hit:
                raise ValueError('invalid command status')
            detail=dict(zip(('group','slot','id','rc'),map(int,hit.groups())))
        else:
            hit=re.fullmatch(r'count=(\d+)',data)
            if not hit:
                raise ValueError('invalid sample size')
            detail=dict(count=int(hit[1]))
        event = dict(epoch=int(epoch),pid=int(pid),kind=kind,index=int(index),
                     ns=int(sec)*10**9+int(rem.ljust(9,'0')),**detail)
        if events.setdefault((kind,index),event) != event:
            raise ValueError('conflicting kernel records')
    return sorted(events.values(),key=lambda e:e['ns'])


def inventory(record):
    tables = {}
    for row in record.get('inventory', []):
        g = int(row['group'])
        key = row['when'], g
        if int(row['errno']) or g not in BLOCKS or int(row['size']) != BLOCKS[g][1]:
            raise ValueError('unavailable or unexpected selector table')
        if key in tables:
            raise ValueError('duplicate reservation table')
        tables[key] = [int(row['slot'+str(i)]) for i in range(BLOCKS[g][1])]
    slots = {}
    for row in record.get('slot', []):
        group, desired, lo, hi = (int(row[x]) for x in ('group','id','lo','hi'))
        base, n = BLOCKS[group]
        i, rem = divmod(lo-base,2)
        if rem or not 0 <= i < n or hi!=lo+1:
            raise ValueError('unexpected A530 MMIO index')
        key = row['key']
        if key in slots or any(v[:2]==(group,i) for v in slots.values()):
            raise ValueError('reused slot or event name')
        for step in ('assigned','sampled'):
            if tables[step,group][i] != desired:
                raise ValueError('software reservation changed')
        slots[key] = (group,i,desired)
    if not slots:
        raise ValueError('need an audited A530 sample')
    initial = {g:[v if v < 0xfffffffe else None for v in values]
               for (tag,g),values in tables.items() if tag=='before'}
    return slots, initial


def summarize(record, events):
    slots, initial = inventory(record)
    meta = record['begin'][0]
    raw = record['absolute']
    if [int(r['tick']) for r in raw] != list(range(int(meta['seconds'])+1)):
        raise ValueError('incomplete snapshot history')
    if any(r['ok']!='1' for r in raw):
        raise ValueError('one or more failed reads')
    stamps = [int(r['ns']) for r in raw]
    if any(a>=b for a,b in zip(stamps,stamps[1:])):
        raise ValueError('unordered snapshots')
    wanted = {(g,i):v for g,i,v in slots.values()}
    rows = []
    for t in stamps:
        candidates = [e for e in events if e['kind']=='read' and -1000000 <= e['ns']-t < 100000000]
        if not candidates:
            rows.append(None)
            continue
        if len(candidates)!=1 or candidates[0]['count']!=len(wanted):
            raise ValueError('ambiguous selector correspondence')
        rows.append(candidates[0])
    pids = {r['pid'] for r in rows if r}
    if len(pids)>1:
        raise ValueError('mixed observer processes')
    cp = [e for e in events if e['kind']=='cp' and e['pid'] in pids and
          int(meta['ns'])<=e['ns']<=stamps[0]+1000000]
    epochs = [r['epoch'] if r else None for r in rows]
    stable = [i for i in range(1,len(epochs))
              if epochs[i] is not None and epochs[i]==epochs[i-1]]
    restarts = [i for i in range(1,len(epochs))
                if None not in epochs[i-1:i+1] and epochs[i]!=epochs[i-1]]
    out = {}
    for key,(g,i,v) in slots.items():
        waits = [row['rc'] for row in cp if (row['group'],row['slot'],row['id'])==(g,i,v)]
        delta = [int(b[key])-int(a[key]) for a,b in zip(raw,raw[1:])]
        out[key]=dict(group=g,slot=i,desired=v,cp_results=waits,
                      rollbacks=[j for j,d in enumerate(delta,1) if d<0],deltas=delta)
    aliases = []
    for x,y in combinations(slots,2):
        if slots[x][0]!=slots[y][0]:
            continue
        values=list(zip(out[x]['deltas'],out[y]['deltas']))
        if sum(max(a,b)>=1000 for a,b in values)>=3 and all(
                min(a,b)>=0 and abs(a-b)*1000<=max(a,b) for a,b in values):
            aliases.append([x,y])
    return dict(app=meta['app'],stamp_ns=stamps,initial=initial,events=out,
                read_epochs=epochs,stable_ticks=stable,restart_ticks=restarts,
                lockstep=aliases,opens=record.get('gpu_open',[]))


def line(result):
    r=result['events']
    back={k:v['rollbacks'] for k,v in r.items() if v['rollbacks']}
    failed={k:v['cp_results'] for k,v in r.items() if any(v['cp_results'])}
    return (f"{result['app']} epochs={result['read_epochs']} failed_waits={failed} "
            f"rollbacks={back} lockstep={result['lockstep']}")


if __name__=='__main__':
    cli=argparse.ArgumentParser(description=__doc__)
    cli.add_argument('directory',type=Path)
    cli.add_argument('--json',action='store_true')
    args=cli.parse_args()
    path=args.directory/'pc'
    events=observations(path.read_text()) if path.is_file() else []
    rows=[summarize(r,events) for r in records((args.directory/'counters').read_text()) if r.get('slot')]
    if not rows:
        raise ValueError('no audited snapshots')
    if args.json:
        print(json.dumps(rows,indent=2))
    else:
        for row in rows:
            print(line(row))
