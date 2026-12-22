#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""Check all six faces of both OpenXR cube layers on the Pacific panel."""
import argparse
from collections import Counter
import json
import math
import os
from pathlib import Path
import struct

from check_layers import H, ROOT, W, lattice, pixel, srgb

# In face order +X, -X, +Y, -Y, +Z, -Z. Primary colors on the first
# visible corner and complementary colors on its opposite.
COLORS = ((1, 0, 0), (0, 1, 1), (0, 1, 0), (1, 0, 1), (1, 1, 0), (0, 0, 1))


def face(x, y, sign):
    # The two rotations align (1,1,-1) and (-1,-1,1) with -Z. Rotate
    # the view ray back into each cube with Rodrigues' formula. The axes
    # are diagonals, so rotation preserves (x-y) and mixes (x+y) and z.
    d = sign / math.sqrt(3)
    v = ((x-y)/2 + (x+y)*d/2 + d, (y-x)/2 + (x+y)*d/2 + d, d*(x+y-1))
    order = sorted(range(3), key=lambda i: abs(v[i]), reverse=True)
    axis = order[0]
    if abs(v[axis]) - abs(v[order[1]]) < .08:
        return None
    return 2*axis + int(v[axis] < 0)


def probes():
    alpha = 64/255  # quarter opacity quantized to RGBA8
    for i in range(-8, 9):
        for j in range(-8, 9):
            x, y = i*.06, j*.06
            a, b = face(x, y, 1), face(x, y, -1)
            if a is None or b is None:
                continue
            rgb = tuple(srgb((1-alpha)*c + alpha*d) for c, d in zip(COLORS[a], COLORS[b]))
            yield x, y, a, b, rgb


def verify(sample):
    counts = [Counter(), Counter()]
    worst = 0
    for eye in range(2):
        for x, y, a, b, rgb in probes():
            got = sample(eye, x, y)
            error = max(abs(c-d) for c, d in zip(rgb, got))
            if error > 3:
                raise ValueError(f'eye {eye} faces {a},{b} ray {x:.2f},{y:.2f} expected {rgb}, got {got}')
            worst = max(worst, error)
            counts[eye].update((a, b))
        if set(counts[eye]) != set(range(6)):
            raise ValueError(f'eye {eye} missing faces')
    return dict(rays=sum(sum(c.values()) for c in counts)//2, hits_per_face=counts, max_rgb_error=worst)


def capture(data, meshes):
    if len(data) != 16 + 2*W*H*4 or struct.unpack_from('<3I', data) != (2*W, H, 1):
        raise ValueError('expected 2560x1440 RGBA_8888 screencap with 16-byte header')

    def sample(eye, x, y):
        # A sky at infinity depends on ray direction only, with no IPD shift.
        col, row = pixel(meshes[eye], x*W/2, -y*H/2)
        return struct.unpack_from('3B', data, 16 + 4*(2*W*row + eye*W + col))

    return verify(sample)


if __name__ == '__main__':
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument('mesh', type=Path)
    p.add_argument('captures', nargs='+', type=Path)
    args = p.parse_args()
    os.environ.setdefault('REPO', str(ROOT))
    lenses, _ = lattice(args.mesh.read_bytes())
    for path in args.captures:
        print(path.name, json.dumps(capture(path.read_bytes(), lenses)))
