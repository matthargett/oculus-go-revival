#!/usr/bin/env python3
"""Validate saved sweep results offline and print a shareable Markdown table."""
import argparse
import json
from pathlib import Path

import sweep


def verified(path):
    d = path.parent
    result = json.loads(path.read_text())
    request = json.loads((d/'requested.json').read_text())
    api = result['api']
    proof = sweep.verify((d/'scene.log').read_text(), api, request['debug.go.eye'],
                         request['debug.go.eye_height'], request['debug.go.ffr'],
                         center=request['debug.go.center'])
    rows = list(map(sweep.parse, (d/'frames.log').read_text().splitlines()))
    panel = json.loads((d/'monitor.json').read_text())
    recording = d/'collection.json'
    config = json.loads(recording.read_text()) if recording.exists() else {}
    if 'seconds' in config:
        seconds = config['screen'] if result.get('screened_out') else config['seconds']
        data = sweep.analyze(rows, panel, seconds, config['warmup'])
    else:
        # Older recordings saved only elapsed times rounded to 1 ms and 1 us.
        data = sweep.analyze(rows, panel, result['seconds']-.00000051, result['warmup_s']-.00051)
    values = {**proof, **data}
    for k, value in values.items():
        if k != 'sustained' or 'seconds' in config:
            sweep.require(value == result[k], 'Inconsistent ' + k + ' in ' + str(path))
    sweep.require(not result['sustained'] or (result['seconds'] >= 180 and result['passed']),
                  'Short or failed sustained trial')
    return result


def table(results):
    print('| API | Shaded | Eye | Center | Seconds | Returns/s | p99 ms | Slots % | Windows % | Stale/s | Tears/s | Verdict |')
    print('| --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: | --- |')
    for r in sorted(results, key=lambda t: (t['api'], t['ffr'], t['eye'], t['scene'])):
        gates = ', '.join(k for k, ok in r['gates'].items() if not ok)
        verdict = 'pass' if r['passed'] else 'miss (' + gates + ')'
        if r['seconds'] < 180 or r.get('screened_out') or (r['passed'] and not r['sustained']):
            verdict = 'short ' + verdict
        w, h = r['eye']
        u, v = r['scene']
        center = f"{r['center']*100:.1f}%" if r['ffr'] else 'off'
        print(f"| {r['api']} | {u}×{v} | {w}×{h} | {center} | {r['seconds']:.2f} | "
              f"{r['fps']:.3f} | {r['p99_ms']:.3f} | {r['slots_pct']:.3f} | "
              f"{r['windows_pct']:.3f} | {r['stale_per_s']:.3f} | {r['tears_per_s']:.3f} | {verdict} |")


if __name__ == '__main__':
    cli = argparse.ArgumentParser(description=__doc__)
    cli.add_argument('paths', type=Path, nargs='+', help='one or more run directories')
    args = cli.parse_args()
    found = [p/'result.json' for p in args.paths]
    table([verified(path) for path in found])
