#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""Check both eyes of the stationary 16-layer atlas in Android screencap."""
import argparse
import json
import math
import os
from pathlib import Path
import struct

from hello_surface import project, W, H
from lens import lattice

# Geometry and linear RGBA8 blend values in openxr/layer-test/main.cpp.
PALETTE = [(1, .4, .1), (.1, .8, 1), (.85, .35, .75), (1, .95, .3)]
BG = (.055, .10, .18)


def expected(row, left):
    # Left colors are drawn before the 55% black projection.
    return tuple(round(255 * (c * .72 * (.45 if left else 1) + b * .28 * .45))
                 for c, b in zip(PALETTE[row], BG))


def verify(sample):
    rows = []
    worst = 0

    def check(eye, x, y, label, goal, tolerance=6):
        nonlocal worst
        color = sample(eye, x, y)
        delta = max(abs(a - b) for a, b in zip(color, goal))
        if delta > tolerance:
            raise ValueError(f'eye {eye} {label} at {x:.3f},{y:.3f} got {color}, expected {goal}')
        worst = max(worst, delta)
        rows.append((eye, label, color))

    background = tuple(round(c * .45 * 255) for c in BG)
    for eye in (0, 1):
        check(eye, 0, 0, 'gap', background)
        for col in range(4):
            x = (col - 1.5) * .37
            for row in range(3):
                y = (1 - row) * .32
                body = expected(row, col < 2)
                check(eye, x, y, f'tile {col}/{row}', body)
                check(eye, x, y - .105, f'base {col}/{row}', body)
                check(eye, x, y + .119, f'cap {col}/{row}', (115 if col < 2 else 255,)*3, 12)
        for index, x in enumerate((-.16, .16)):
            check(eye, x, .64, f'marker {index}', expected(3, False) if index == eye else background)
    return dict(eyes=2, tiles=24, caps=24, marker_checks=4, probes=len(rows), max_channel_delta=worst)


def pixel(mesh, x, y):
    """Invert the calibrated tangent map at a point within a tile."""
    u, v = W/2, H/2
    for _ in range(10):
        if not (0 <= u < W-1 and 0 <= v < H-1):
            raise ValueError('outside calibrated eye')
        a, b = project(mesh, u, v)
        dx, dy = x - a, y - b
        if math.hypot(dx, dy) < .01:
            return int(u), int(v)
        ax, bx = project(mesh, u+1, v)
        ay, by = project(mesh, u, v+1)
        ax, bx, ay, by = ax-a, bx-b, ay-a, by-b
        det = ax*by - ay*bx
        if abs(det) < 1e-9:
            break
        u += (dx*by - ay*dy)/det
        v += (ax*dy - bx*dx)/det
    raise ValueError('could not invert calibration')


def capture(data, meshes):
    if len(data) != 16 + 2*W*H*4 or struct.unpack_from('<3I', data) != (2*W, H, 1):
        raise ValueError('expected 2560x1440 tightly packed RGBA_8888 and 16-byte header')

    def sample(eye, x, y):
        eye_x = (eye - .5) * .0635
        col, row = pixel(meshes[eye], W/2*(x-eye_x)/1.45, -H/2*y/1.45)
        return struct.unpack_from('3B', data, 16 + 4*(2*W*row + eye*W + col))

    return verify(sample)


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('mesh', type=Path)
    parser.add_argument('captures', type=Path, nargs='+')
    args = parser.parse_args()
    os.environ.setdefault('REPO', str(Path(__file__).resolve().parents[2]))
    grid, _ = lattice(args.mesh.read_bytes())
    for path in args.captures:
        print(path.name, json.dumps(capture(path.read_bytes(), grid)))
