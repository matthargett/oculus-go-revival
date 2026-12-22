#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""Check readback of the five selected tasks and summarize CPU scheduling."""
import argparse
from collections import defaultdict
import json
from pathlib import Path


def report(text):
    rows = defaultdict(list)
    restored = {}
    labels = ('XR', 'GPU', 'GPU I/O', 'renderer', 'renderer I/O')
    arm = None
    stopped = False
    for line in text.splitlines():
        if not line.startswith('wake-idle '):
            continue
        event, stamp, *fields = line.split()[1:]
        data = dict(field.split('=', 1) for field in fields if '=' in field)
        if event == 'arm':
            if arm is not None or data.get('mode') not in ('1','2'):
                raise ValueError('Need exactly one arm')
            arm = int(data['mode'])
        elif event in ('start', 'sample', 'end', 'lost'):
            if event in ('lost', 'end'):
                stopped = True
            role = int(data['role'])
            if role not in range(5) or (not rows[role]) != (event == 'start'):
                raise ValueError('Missing or duplicate start')
            same = tuple(int(data[k]) for k in ('pid', 'tid', 'uid', 'old'))
            if rows[role] and rows[role][0][1] != same:
                raise ValueError('Target identity changed')
            actual = int(data['actual'])
            if actual < 0 and event in ('lost', 'end'):
                continue
            if actual != (1 if arm == 1 else same[-1]):
                raise ValueError('Unexpected live hint')
            stats = [int(t) for t in line.split('stats=')[1].split()]
            if len(stats) != 3:
                raise ValueError('Missing schedstat')
            rows[role].append((int(stamp), same, *stats))
        elif event == 'restore':
            tid = int(data['tid'])
            if data['result']=='ok' and data['after']==data['old']:
                restored[tid]='ok'
            elif data['result']=='exited' and data['after']=='-1':
                restored[tid]='exited'
            else:
                raise ValueError('Could not verify restoration')
        elif event in ('failed','unmatched'):
            raise ValueError(line)
        elif event == 'stop':
            stopped=True
    if not arm or len(rows)!=5:
        raise ValueError('No complete five-thread arm')
    tasks={}
    for role, label in enumerate(labels):
        first, last=rows[role][0], rows[role][-1]
        _,tid,_,old=first[1]
        status='preserved'
        if arm==1 and not old:
            if tid not in restored:
                raise ValueError('Missing restoration for task '+str(tid))
            status=restored[tid]
        ms=last[0]-first[0]
        if ms <= 0 or any(a>b for a,b in zip(first[2:],last[2:])):
            raise ValueError('Invalid schedstat interval')
        tasks[label]=dict(tid=tid,old=old,restoration=status,start_ms=first[0],last_ms=last[0],
            cpu_ms_per_s=round((last[2]-first[2])/(ms*1000),2),
            runnable_ms_per_s=round((last[3]-first[3])/(ms*1000),2),
            slices_per_s=round((last[4]-first[4])*1000/ms,2))
    if not stopped and not restored:
        raise ValueError('Missing end of observation')
    return dict(mode=arm,tasks=tasks)


if __name__=='__main__':
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument('log',type=Path)
    args=parser.parse_args()
    print(json.dumps(report(args.log.read_text()),indent=2))
