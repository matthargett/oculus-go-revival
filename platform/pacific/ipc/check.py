#!/usr/bin/env python3
# SPDX-License-Identifier: Apache-2.0
"""Validate one launch in tag/message logcat format. Require both directions."""
import argparse
from collections import Counter
from pathlib import Path
import re


def check(log):
    lines = [line.strip().split(' ',1)[1] for line in log.splitlines() if line.startswith('PacificIPC ')]
    actors = [re.fullmatch(r'producer=(\d+) receiver=(\d+)',s) for s in lines]
    actors = [m.groups() for m in actors if m]
    if len(actors)!=1 or actors[0][0]==actors[0][1]:
        raise ValueError('expected one producer and a distinct receiver')
    producer,receiver = actors[0]
    if lines.count('PASS stereo IPC')!=1 or any('FAIL' in s or 'failed' in s for s in lines):
        raise ValueError('exchange incomplete')
    expected = Counter()
    for pid,role in ((producer,'render'),(receiver,'sample')):
        if sum(bool(re.fullmatch(fr'pid={pid} role={role} gpu=.+ vk=\d+ sync_fd_features=3',s))
               for s in lines)!=1:
            raise ValueError('missing device or sync_fd support')
        for eye in range(2):
            pattern = fr'pid={pid} ahb={eye} stride=(\d+) size=(\d+) typeBits=[0-9a-f]+ format=37'
            hits = [m.groups() for s in lines if (m:=re.fullmatch(pattern,s))]
            if len(hits)!=1 or int(hits[0][0])<1280 or int(hits[0][1])<1280*1440*4:
                raise ValueError('incomplete AHardwareBuffer import')
    colors = ['ff0000ff,ffff0000','ff00ff00,ffff00ff','ff00ffff,ffffff00']
    for r,color in enumerate(colors):
        expected[f'pid={producer} submit sequence={2*r+1} imported={int(r>0)} exported=1'] += 1
        expected[f'pid={receiver} submit sequence={2*r+2} imported=1 exported=1'] += 1
        expected[f'pid={receiver} pair={r} pixels=1843200,1843200 wrong=0,0 center={color}'] += 1
    expected[f'pid={producer} submit sequence=0 imported=1 exported=0'] += 1
    if expected!=Counter(s for s in lines if ' submit ' in s or ' pair=' in s):
        raise ValueError('missing or incorrect handoff, eye count, color or sample')
    return 'PASS 2 processes, 2 shared 1280x1440 eyes, 6 sync FDs, 11059200 GPU texel checks'


def check_uids(log, timeline):
    peers=re.findall(r'^PacificIPC signed caller_uid=(\d+) receiver_uid=(\d+)[ \t]*$',log,re.M)
    if len(peers)!=1 or peers[0][0]==peers[0][1] or any(not 10000<=int(u)<20000 for u in peers[0]):
        raise ValueError('expected distinct Binder app UIDs')
    for role,uid in zip(('client','service'),peers[0]):
        pattern=fr'^package:org\.gorevival\.xr14\.ipc\.{role} uid:(\d+)[ \t]*$'
        if re.findall(pattern,timeline,re.M)!=[uid]:
            raise ValueError('installed app UID mismatch')
    return 'PASS distinct client and service app UIDs'


if __name__=='__main__':
    cli=argparse.ArgumentParser(description=__doc__)
    cli.add_argument('log',type=Path)
    cli.add_argument('--uids',type=Path,help='also validate the split guest runner package listing')
    args=cli.parse_args()
    data=args.log.read_text(errors='replace')
    result=check(data)
    if args.uids:
        print(check_uids(data,args.uids.read_text(errors='replace')))
    print(result)
