#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""Split one bounded read-only telemetry reader, preserving per-stream output."""
import os
from pathlib import Path
import re
import sys
from contextlib import ExitStack


def split(source, j, g, tag):
    files = dict(bcl=j/f'bcl{tag}', irq=j/f'irq{tag}', clock=j/f'clock{tag}',
                 tele=g/f'tele{tag}', timing=j/f'probe{tag}')
    if any(p.exists() for p in files.values()):
        raise FileExistsError('telemetry output exists')
    headers, sample, irq, alerts = [], {}, [], []
    outputs = None
    last, prev = -1, -1
    with ExitStack() as stack:
        for line in source:
            if len(line)>4096 or not line.endswith('\n'):
                raise ValueError('invalid or truncated sample')
            kind, data = line.rstrip('\r\n').split(' ',1)
            if kind == 'H' and not outputs:
                headers.append(data)
            elif kind in ('S','C','T') and kind not in sample:
                sample[kind] = data
            elif kind == 'I' and 'bcl_' in data:
                irq.append(data)
            elif kind == 'A':
                alerts.append(data)
            elif kind == 'P':
                ns, end = map(int,data.split())
                if len(headers)!=13 or set(sample)!=set('SCT') or len(irq)!=2:
                    raise ValueError('incomplete telemetry')
                stamp = sample['S'].split()[0]
                if not re.fullmatch(r'\d+\.\d+',stamp) or not sample['C'].startswith(stamp+' ') or not sample['T'].startswith(stamp+' '):
                    raise ValueError('stamp mismatch')
                if not ns > prev or not float(stamp)>last or end<ns:
                    raise ValueError('nonmonotonic telemetry')
                if len(sample['C'].split())!=4 or ' hints=' not in sample['T'] or ' clears=' not in sample['T']:
                    raise ValueError('bad clock or missing governor')
                if not outputs:
                    outputs={k:stack.enter_context(p.open('x')) for k,p in files.items()}
                    outputs['bcl'].write('\n'.join(headers)+'\n')
                outputs['bcl'].write('\n'.join([sample['S'],*alerts[-36:]])+'\n')
                outputs['irq'].write('\n'.join([sample['S'],*irq,*alerts[-40:]])+'\n')
                outputs['clock'].write(sample['C']+'\n')
                outputs['tele'].write(sample['T']+'\n')
                outputs['timing'].write(f'{stamp} {ns} {end}\n')
                for f in outputs.values():
                    f.flush()
                last, prev = float(stamp), end
                sample, irq, alerts = {}, [], []
            else:
                raise ValueError('unexpected sample')
    if not outputs or sample:
        raise ValueError('stream ended before a complete record')


if __name__=='__main__':
    os.umask(0o077)
    split(sys.stdin, Path(os.environ['J']), Path(os.environ['G']), sys.argv[1])
