#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""Check a stationary Pacific hello_xr ViewFront cube in raw Android screencap output."""
import argparse
import json
import os
from pathlib import Path
import struct

from lens import lattice

W, H = 1280, 1440
# hello_xr v1.1.65, openxr_program.cpp and geometry.h. A 25 cm cube
# centered at z = -2 m has a blue front at 1.875 m. display.cpp requests
# 63.5 mm IPD and 90 degree FOV in each axis.
EXPECTED = W / 2 * 0.0635 / (2 - 0.25 / 2)


def project(mesh, x, y):
    """Interpolate blue-channel rays using the same diagonal as lens.py."""
    x, y = x * 32 / W, y * 32 / H
    i, j = int(x), int(y)
    u, v, d = x - i, y - j, 1
    if u + v > 1:
        i, j = i+1, j+1
        u, v, d = 1-u, 1-v, -1
    a = j*33+i
    weights = [(a, 1-u-v), (a+d, u), (a+33*d, v)]
    return [sum(mesh[q][k]*w for q, w in weights) * scale
            for k, scale in ((6, W/2), (7, H/2))]


def face(points, mesh):
    if not 8000 <= len(points) <= 14000:
        raise ValueError('missing or unexpected blue face area')
    xs, ys = zip(*points)
    w, h = max(xs)-min(xs)+1, max(ys)-min(ys)+1
    if not (90 <= w <= 122 and 90 <= h <= 122 and len(points) >= .95*w*h):
        raise ValueError('expected a solid square blue face')
    # Coordinates in panel pixel indices. Add 0.5 for texel-center sampling.
    x, y = sum(xs)/len(points), sum(ys)/len(points)
    x0, y0 = project(mesh, x+.5, y+.5)
    return dict(area=len(points), size=[w, h], panel_center=[x, y],
                source_offset=[round(x0, 4), round(y0, 4)])


def check(raw, meshes, *, center_only=False):
    if len(raw) != 16 + 2*W*H*4 or struct.unpack_from('<3I', raw) != (2*W, H, 1):
        raise ValueError('expected tightly packed 2560x1440 RGBA_8888 screencap with 16-byte header')
    points = [[], []]
    at = 16
    while True:
        at = raw.find(b'\x00\x00\xff\xff', at)
        if at == -1:
            break
        if at % 4 == 0:
            y, col = divmod((at-16)//4, 2*W)
            eye, x = divmod(col, W)
            # Monado also shows blue reference-space cubes near the edges.
            # Only the ViewFront cube is predicted by the disparity model.
            if center_only and not (W//4 <= x < 3*W//4 and H//4 <= y < 3*H//4):
                at += 4
                continue
            points[eye].append((x, y))
            if len(points[eye]) > 14000:
                raise ValueError('excess blue face area')
        at += 1
    left, right = (face(points[e], meshes[e]) for e in range(2))
    lx, ly = left['source_offset']
    rx, ry = right['source_offset']
    delta = lx - rx
    if abs(ly-ry) > 1.5 or abs(ly+ry) > 6 or abs(lx+rx) > 6:
        raise ValueError('stationary ViewFront centers out of alignment')
    if abs(delta-EXPECTED) > 2:
        raise ValueError(f'unexpected stereo disparity {delta:.3f} source pixels')
    return dict(left=left, right=right, disparity_px=round(delta, 4),
                expected_px=round(EXPECTED, 4))


if __name__ == '__main__':
    cli = argparse.ArgumentParser(description=__doc__)
    cli.add_argument('mesh', type=Path)
    cli.add_argument('capture', type=Path, nargs='+')
    cli.add_argument('--center-only', action='store_true',
                     help='limit the blue face search to the central half of each eye in both axes')
    args = cli.parse_args()
    os.environ.setdefault('REPO', str(Path(__file__).resolve().parents[2]))
    grid, _ = lattice(args.mesh.read_bytes())
    for path in args.capture:
        print(path.name, json.dumps(check(path.read_bytes(), grid, center_only=args.center_only)))
