#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""Verify stationary, lit Prism captures against the owner's Pacific mesh."""
import argparse
import json
import os
from pathlib import Path
import struct
import sys

ROOT = Path(__file__).resolve().parents[4]
sys.path.insert(0, str(ROOT / 'openxr/prism14'))
from hello_surface import H, W, project
from lens import lattice


def verify(data, meshes):
    if (len(data) != 16+2*W*H*4 or
            struct.unpack_from('<3I', data) != (2*W, H, 1)):
        raise ValueError('expected 2560x1440 RGBA_8888 Android screencap')
    result = []
    for eye, mesh in enumerate(meshes):
        # Reuse the blue-ray interpolation with each channel in turn.
        rays = [[(*q[:6], *q[k:k+2]) for q in mesh] for k in (2, 4, 6)]
        counts = dict(inner=0, inner_lit=0, outer=0, outer_lit=0,
                      center=0, center_lit=0, vertical=0, vertical_lit=0)
        for row in range(4, H, 8):
            for col in range(4, W, 8):
                # Require all three rays to be safely inside or outside.
                # Leave .02 tangent units for interpolation and motion.
                xy = [project(m, col+.5, row+.5) for m in rays]
                x = [2*u/W for u, _ in xy]
                y = [2*v/H for _, v in xy]
                if max(map(abs, x+y)) < .55:
                    zone = 'center'
                elif min(map(abs, x)) > 1.02 and max(map(abs, y)) < .95:
                    zone = 'inner' if (x[0] > 0) != bool(eye) else 'outer'
                elif min(map(abs, y)) > 1.02 and max(map(abs, x)) < .95:
                    zone = 'vertical'
                else:
                    continue
                at = 16 + 4*(2*W*row + eye*W + col)
                counts[zone] += 1
                counts[zone+'_lit'] += max(data[at:at+3]) > 8
        counts['ok'] = (min(counts[k] for k in ('inner', 'outer', 'vertical', 'center')) > 100
                        and counts['center_lit'] > .98*counts['center']
                        and counts['inner_lit'] == counts['outer_lit'] == counts['vertical_lit'] == 0)
        result.append(counts)
    return result


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('mesh', type=Path)
    parser.add_argument('panel', type=Path)
    args = parser.parse_args()
    os.environ.setdefault('REPO', str(ROOT))
    meshes, _ = lattice(args.mesh.read_bytes())
    results = verify(args.panel.read_bytes(), meshes)
    print(json.dumps(results))
    sys.exit(0 if all(r['ok'] for r in results) else 1)
