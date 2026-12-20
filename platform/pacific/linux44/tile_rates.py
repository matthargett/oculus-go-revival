#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""Stable, same-startup A530 counter deltas. Units are events per second."""
import argparse, json
from pathlib import Path
from gpu_slots import observations,summarize
from pmu_report import records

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
    return dict(app=m['app'],capacity=cap,epochs=m['read_epochs'],stable_ticks=ok,suspect=m['lockstep'],
                slots={k:v['slot'] for k,v in e.items()},events_per_s=rates)

def series(root):
    obs=observations((root/'pc').read_text())
    return [rates(rec,obs) for rec in records((root/'counters').read_text()) if rec.get('tile')]
if __name__=='__main__':
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument('path',type=Path)
    parser.add_argument('--json',action='store_true')
    args=parser.parse_args()
    rows=series(args.path)
    if not rows:raise ValueError('no tile profiles')
    if args.json:print(json.dumps(rows,indent=2))
    else:
        print('App capacity_bytes stable_ticks',*FIELDS,'suspect_pair_count')
        for r in rows:
            print(r['app'],r['capacity'],len(r['stable_ticks']),
                  *['%.0f'%r['events_per_s'][k] if r['events_per_s'][k] is not None else '--' for k in FIELDS],len(r['suspect']))
