#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""Stable, same-startup A530 counter deltas. Units are events per second."""
import argparse, json
from pathlib import Path
from gpu_slots import observations,summarize
from pmu_report import decode, records

FIELDS=('ras_super_tiles','rb_pass','rb_color_write','rb_stall_ccu','rb_busy','uche_vsc_write','vsc_busy','vsc_eot','uche_gmem_beats','gmem_read','gmem_write','color_blocks','color_hit','sp_lm_load','sp_lm_store','lm_bank_conflict','sp_busy','gpr_read','gpr_write')
def rates(rec,obs):
    cap=int(rec['tile'][0]['gmem_bytes'])
    if cap<=0:raise ValueError('unknown GMEM size')
    m=summarize(rec,obs)
    e=m['events']
    if len(e)!=32 or not set(FIELDS)<=set(e) or m['opens']:
        raise ValueError('incomplete 32-event profile')
    if any(any(v['cp_results']) for v in e.values()):raise ValueError('command error')
    ts=m['stamp_ns']
    ok=[i for i in m['stable_ticks'] if all(v['deltas'][i-1]>=0 for v in e.values())]
    ns=sum(ts[i]-ts[i-1] for i in ok)
    masks={x for pair in m['lockstep'] for x in pair}
    rates={k:sum(v['deltas'][i-1] for i in ok)*1e9/ns if ns and k not in masks else None for k,v in e.items()}
    selectors={k:(v['group'],v['slot'],v['desired']) for k,v in e.items()}
    reserved=sum(m['initial'][g][i]==d for g,i,d in selectors.values())
    return dict(sample_ns=(ts[0],ts[-1]),reserved_before=reserved,selectors=selectors,
                live_assignments=sum(len(v['cp_results']) for v in e.values()),
                app=m['app'],capacity=cap,epochs=m['read_epochs'],stable_ticks=ok,suspect=m['lockstep'],
                slots={k:v['slot'] for k,v in e.items()},events_per_s=rates)

def lease_status(row, leases, home):
    """Check held selectors before trusting even a stable set of snapshots."""
    if row['app']=='home':
        return 'priming'
    if home is None or home['epochs'][-1] is None:
        return 'missing-home'
    first,last = row['sample_ns']
    before = [s for t,s in leases if t<first]
    if (not before or before[-1]!='acquired' or
            any(first<=t<=last for t,_ in leases)):
        return 'no-continuous-lease'
    if row['reserved_before']!=32 or row['live_assignments']:
        return 'reassigned'
    if row['selectors']!=home['selectors']:
        return 'changed-slots'
    if row['epochs'][0] is None or row['epochs'][0]<=home['epochs'][-1]:
        return 'unconfirmed-restart'
    if not row['stable_ticks']:
        return 'no-stable-ticks'
    return 'held'


def series(root):
    obs=observations((root/'pc').read_text())
    log=(root/'counters').read_text()
    leases=[]
    for line in log.splitlines():
        if not line.startswith('PMU lease '):
            continue
        fields=dict(decode(line[len('PMU lease '):]))
        t=int(fields['ns'])
        if leases and leases[-1][0]>=t:
            raise ValueError('unordered lease events')
        leases.append((t,'acquired' if fields.get('acquired')=='32' else 'released'))
    rows=[]
    home=None
    for rec in records(log):
        if not rec.get('tile'):
            continue
        row=rates(rec,obs)
        if row['app']=='home':
            home=row
        row['lease']=lease_status(row,leases,home)
        if row['lease']!='held':
            row['events_per_s']=dict.fromkeys(row['events_per_s'])
        rows.append(row)
    return rows

if __name__=='__main__':
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument('path',type=Path)
    parser.add_argument('--json',action='store_true')
    args=parser.parse_args()
    rows=series(args.path)
    if not rows:raise ValueError('no tile profiles')
    if args.json:print(json.dumps(rows,indent=2))
    else:
        print('App lease capacity_bytes stable_ticks',*FIELDS,'suspect_pair_count')
        for r in rows:
            print(r['app'],r['lease'],r['capacity'],len(r['stable_ticks']),
                  *['%.0f'%r['events_per_s'][k] if r['events_per_s'][k] is not None else '--' for k in FIELDS],len(r['suspect']))
