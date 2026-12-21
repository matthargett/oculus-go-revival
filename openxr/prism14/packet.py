# SPDX-License-Identifier: GPL-3.0-only
"""Join warp gyro timestamps to native frame IDs and exact layer presentations."""
import argparse
import gzip
import json
from pathlib import Path

from history import distribution, join


def decode(log):
    stamps = {}
    last_id = last_sample = 0
    for line in log.split('Prism eye=')[-1].splitlines():
        if not line.startswith('PacificXR XR_PACKET '):
            continue
        fields = line.split()[2:]
        if len(fields) != 18:
            raise ValueError('partial warp packet group')
        for start in range(0, 18, 3):
            post,sample,gyro = map(int,fields[start:start+3])
            if not (post > last_id and last_sample < sample and 0 <= gyro <= sample):
                raise ValueError('invalid or unordered warp packet')
            stamps[post] = (sample,gyro)
            last_id,last_sample = post,sample
    return stamps


def analyze(log,timeline):
    stamps = decode(log)
    history,rows = join(log,timeline)
    groups = {k:[] for k in ('all','fresh','repeat','unclassified')}
    last = None
    reused = 0
    for shown,_,f in rows:
        if f.id not in stamps:
            raise ValueError('missing displayed warp packet')
        sample,gyro = stamps[f.id]
        if not (0 < f.begin <= f.sample == sample <= f.swap and sample <= f.ready <= shown):
            raise ValueError('unmatched warp sample or invalid clock order')
        kind = 'unclassified'
        if last and f.id == last.id + 1:
            kind = 'fresh' if f.pair != last.pair else 'repeat'
            if gyro and gyro == stamps[last.id][1]:
                reused += 1
        for k in ('all',kind):
            groups[k].append((gyro,sample,f.ready,shown))
        last = f
    def stats(g):
        valid = [r for r in g if r[0]]
        return dict(displayed=len(g),tracked=len(valid),held=len(g)-len(valid),
                    gyro_to_sample_ms=distribution(r[1]-r[0] for r in valid),
                    sample_to_ready_ms=distribution(r[2]-r[1] for r in valid),
                    sample_to_present_ms=distribution(r[3]-r[1] for r in valid),
                    gyro_to_present_ms=distribution(r[3]-r[0] for r in valid))
    return dict(missing_slots=history['missing_slots'],confirmed=history['confirmed'],
                reused_gyro=reused,groups={k:stats(v) for k,v in groups.items()})


def read(path):
    if path.suffix=='.gz':
        with gzip.open(path,'rt',errors='replace') as stream:
            return stream.read()
    return path.read_text(errors='replace')


if __name__=='__main__':
    cli = argparse.ArgumentParser(description=__doc__)
    cli.add_argument('log', type=Path)
    cli.add_argument('timeline', type=Path)
    args = cli.parse_args()
    print(json.dumps(analyze(read(args.log),read(args.timeline)),indent=2))
