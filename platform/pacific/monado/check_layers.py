#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""Verify Monado's stationary Pacific 16-layer GLES and Vulkan panel captures."""
import argparse
import json
import os
from pathlib import Path
import struct
import sys

ROOT = Path(__file__).resolve().parents[3]
sys.path.insert(0, str(ROOT / 'openxr/prism14'))
from check_ordered import BG, PALETTE, pixel
from hello_surface import H, W, project
from lens import lattice


def srgb(c):
    return round(255 * (12.92*c if c <= .0031308 else 1.055*c**(1/2.4) - .055))


def probes():
    """Positions are in metres at z=-1.45, matching openxr/layer-test."""
    background = tuple(srgb(c * .45) for c in BG)

    def tile(row, dark):
        # Straight and premultiplied atlas halves describe identical light.
        # Composite in linear space before applying the panel transfer once.
        return tuple(srgb(.72*c*(.45 if dark else 1) + .28*b*.45)
                     for c, b in zip(PALETTE[row], BG))

    for eye in (0, 1):
        for col in range(4):
            x = (col - 1.5)*.37
            dark = col < 2
            for row in range(3):
                y = (1-row)*.32
                for dx in (-.10, 0, .10):
                    for dy in (-.105, -.05, 0, .05, .08):
                        yield eye, x+dx, y+dy, 'body', tile(row, dark)
                    yield eye, x+dx, y+.119, 'cap', (srgb(.45 if dark else 1),)*3
            for y in (-.16, .16):
                yield eye, x, y, 'gap', background
        for x in (-.37, 0, .37):
            for y in (-.32, 0, .32):
                yield eye, x, y, 'gap', background
        yield eye, 0, -.64, 'gap', background
        for index, x in enumerate((-.16, .16)):
            for dx in (-.06, 0, .06):
                for dy in (-.015, 0, .015):
                    yield (eye, x+dx, .64+dy, 'marker',
                           tile(3, False) if index == eye else background)


def verify(sample):
    counts = dict(body=0, cap=0, gap=0, marker=0)
    worst = 0
    for eye, x, y, kind, goal in probes():
        color = sample(eye, x, y)
        delta = max(abs(a-b) for a, b in zip(color, goal))
        if delta > 3:
            raise ValueError(f'eye {eye} {kind} at {x:.3f},{y:.3f} got {color}, expected {goal}')
        counts[kind] += 1
        worst = max(worst, delta)
    return dict(eyes=2, tiles=24, probes=sum(counts.values()), counts=counts, max_rgb_error=worst)


def capture(data, meshes):
    if len(data) != 16 + 2*W*H*4 or struct.unpack_from('<3I', data) != (W*2, H, 1):
        raise ValueError('expected 2560x1440 RGBA_8888 screencap with 16-byte header')

    def sample(eye, x, y):
        eye_x = (eye - .5)*.0635
        col, row = pixel(meshes[eye], W/2*(x-eye_x)/1.45, -H/2*y/1.45)
        return struct.unpack_from('3B', data, 16 + 4*(2*W*row + eye*W + col))

    return verify(sample)


def differences(a, b):
    """Yield RGB differences, ignoring screencap header and alpha."""
    if len(a) != len(b) or len(a) % 4:
        raise ValueError('incompatible captures')
    for k in range(16, len(a), 4):
        if a[k:k+3] != b[k:k+3]:
            yield (k-16)//4, max(abs(a[k+i]-b[k+i]) for i in range(3))


def compare(gles, vulkan):
    count = peak = 0
    for index, delta in differences(gles, vulkan):
        if delta > 3:
            row, col = divmod(index, 2*W)
            raise ValueError(f'GLES/Vulkan delta {delta} at {col},{row} in fixed-pose pair')
        peak = max(peak, delta)
        count += 1
    return dict(pixels=2*W*H, changed=count, max_rgb_delta=peak)


def sky_edge(radius, before, after, channel):
    # Monado uses a black border for a projection but clamps inside the
    # selected cube face. Their 256-square uniform backgrounds can differ
    # within half a projection texel and one compositor sample of the edge.
    # A transition away from black may only brighten the sky channel.
    sample = 2/min(W, H)
    if not 1 - 1/256 - sample <= radius <= 1 + sample:
        return False
    peak = srgb(BG[channel] * .45)
    return before < after <= peak + 3 and after-before <= peak - srgb(BG[channel] * .225) + 3


def curved(flat, arcs, meshes, *, cube=False):
    # Only the two bright centre-row quads become a cylinder and equirect2.
    # Use the blue ray, with room for the separate RGB distortion meshes.
    counts = [[0, 0], [0, 0]]
    edges = [[0]*3 for _ in range(2)]
    if cube:
        # project() reads offsets 6 and 7. At the outer boundary use each
        # channel's own lens calibration instead of the blue approximation.
        channels = [[[tuple(p[:6]) + tuple(p[k:k+2]) for p in eye]
                     for k in (2, 4, 6)] for eye in meshes]
    changed = 0
    for index, delta in differences(flat, arcs):
        changed += 1
        if delta <= 2:
            continue
        row, col = divmod(index, 2*W)
        eye, local = divmod(col, W)
        u, v = project(meshes[eye], local+.5, row+.5)
        if cube and max(abs(u)/(W/2), abs(v)/(H/2)) > .9:
            for channel in range(3):
                at = 16 + 4*index + channel
                if abs(arcs[at] - flat[at]) <= 2:
                    continue
                a, b = project(channels[eye][channel], local+.5, row+.5)
                radius = max(abs(a)/(W/2), abs(b)/(H/2))
                if not sky_edge(radius, flat[at], arcs[at], channel):
                    raise ValueError(f'unexpected cube edge at {col},{row} channel {channel}')
                edges[eye][channel] += 1
            continue
        x = 1.45*u/(W/2) + (eye-.5)*.0635
        y = -1.45*v/(H/2)
        shape = int(x > .37)
        dx = abs(x - (shape+.5)*.37)
        # The atlas cap covers the last seven of the 62 sampled texels.
        cap = .135 - .27*7/62
        edge = min(abs(dx-.165), abs(abs(y)-.135), abs(y-cap))
        if dx > .195 or abs(y) > .15 or edge > .03:
            raise ValueError(f'unexpected flat/curved change at {col},{row}')
        counts[eye][shape] += 1
    if any(value < 100 for pair in counts for value in pair):
        raise ValueError(f'missing cylinder or equirect2 edge changes per eye {counts}')
    result = dict(changed=changed, over_two_by_eye_and_shape=counts)
    if cube:
        if any(n < 100 for eye in edges for n in eye):
            raise ValueError(f'missing sky transitions per channel {edges}')
        result['sky_by_eye_and_channel'] = edges
    return result


def main():
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument('mesh', type=Path)
    p.add_argument('captures', type=Path, nargs='+')
    p.add_argument('--compare', action='store_true',
                   help='expect a fixed-pose quartet in flat GLES, flat Vulkan, arcs GLES, arcs Vulkan order')
    p.add_argument('--cube', action='store_true',
                   help='compare the curved cube clients instead of the arcs clients')
    args = p.parse_args()
    if args.cube and not args.compare:
        p.error('--cube requires --compare')
    if args.compare and len(args.captures) != 4:
        p.error('--compare requires four captures')
    os.environ.setdefault('REPO', str(ROOT))
    meshes, _ = lattice(args.mesh.read_bytes())
    batch = []
    for path in args.captures:
        data = path.read_bytes()
        print(path.name, json.dumps(capture(data, meshes)))
        if args.compare:
            batch.append(data)
    if args.compare:
        gl, vk, gl_arcs, vk_arcs = batch
        print('flat', json.dumps(compare(gl, vk)))
        print('cube' if args.cube else 'arcs', json.dumps(compare(gl_arcs, vk_arcs)))
        print('GLES', json.dumps(curved(gl, gl_arcs, meshes, cube=args.cube)))
        print('Vulkan', json.dumps(curved(vk, vk_arcs, meshes, cube=args.cube)))


if __name__ == '__main__':
    main()
