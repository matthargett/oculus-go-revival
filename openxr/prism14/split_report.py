# SPDX-License-Identifier: GPL-3.0-only
"""Summarize complete 72-submission windows from the last Prism launch."""
import argparse
import gzip
import json
from pathlib import Path
import re

WINDOW = re.compile(r'Prism XR_SPLIT frame=(\d+) handoff=(\d+) skip=(\d+) err=(\d+) mean_us=(\d+) max_us=(\d+)')
KEPT = re.compile(r'PacificXR XR_SPACING last=(\d+) first=(\d+) publish=(\d+) now=(\d+) slot=(\d+)')


def measure(log):
    # Force-stopping a control client can append its last block to the
    # next file before the replacement client prints its eye dimensions.
    _,marker,log = log.rpartition('Prism eye=')
    if not marker:
        raise ValueError('missing Prism launch')
    modes = re.findall(r'^Prism XR_SPLIT mode=(\S+) proc=(\d) result=(-?\d+)',log,re.M)
    if len(modes)!=1:
        raise ValueError('expected one split mode')
    mode,proc,result = modes[0]
    if mode not in ('profile-control','control','yield','profile'):
        raise ValueError('unknown mode')
    if mode in ('yield','profile') and (proc,result)!=('1','0'):
        raise ValueError('runtime handoff unavailable')
    frames = grants = skips = total = peak = kept = last_slot = 0
    for line in log.splitlines():
        line = line.rstrip()
        if line.startswith('Prism XR_SPLIT frame='):
            m = WINDOW.fullmatch(line)
            if not m:
                raise ValueError('incomplete split marker')
            frame,ok,skip,err,mean,worst = map(int,m.groups())
            if frame!=frames+72 or ok+skip!=72 or err or mean>worst:
                raise ValueError('broken split sequence')
            if ok and mode.endswith('control'):
                raise ValueError('handoff in control')
            frames = frame
            grants += ok
            skips += skip
            total += mean
            peak = max(peak,worst)
        elif line.startswith('PacificXR XR_SPACING '):
            m = KEPT.fullmatch(line)
            if not m:
                raise ValueError('incomplete spacing marker')
            last,first,pub,now,slot = map(int,m.groups())
            if not (0<last<=first<pub<=now<=slot and 4000000<=slot-pub<10000000
                    and 21000000<=slot-first<=27807600 and slot>last_slot):
                raise ValueError('invalid split interval')
            kept += 1
            last_slot = slot
        elif 'XR_SPLIT disabled' in line:
            raise ValueError('handoff failed')
    if not frames:
        raise ValueError('no complete windows')
    return dict(mode=mode,submissions=frames,grants=grants,skips=skips,
                host_mean_us=round(total*72/frames,2),host_max_us=peak,
                kept_slots_in_log=kept,guard_skips_in_log=log.count('PacificXR XR_GUARD '))


if __name__=='__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('log',type=Path)
    path = parser.parse_args().log
    with (gzip.open if path.suffix=='.gz' else open)(path,'rt',errors='replace') as f:
        print(json.dumps(measure(f.read()),indent=2))
