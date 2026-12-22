#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""Check a later SF capture independently of the first frame's XR_RGB comparison."""
import argparse
from array import array
import hashlib
import json
from pathlib import Path
import re
import struct
import sys

from result import result

W, H = 1280, 1440


def unpack(raw):
    if len(raw) != 16 + 2 * W * H * 4 or struct.unpack_from('<III', raw) not in (
            (2 * W, H, 1), (2 * W, H, 2)):
        raise ValueError('expected Android 14 screencap, 2560x1440 RGBA/RGBX')
    pixels = array('I')
    pixels.frombytes(raw[16:])
    if pixels.itemsize != 4:
        raise ValueError('32-bit unsigned int required')
    if sys.byteorder != 'little':
        pixels.byteswap()
    return pixels


def disparity(p):
    # The room and sky are at infinity. Match foreground blocks independently
    # so the fixed background cannot conceal reversed or missing parallax.
    positive, negative = [], []
    for origin_y in range(384, 1152, 64):
        for origin_x in range(64, W-64, 64):
            points = [(y * 2 * W + x) for y in range(origin_y,origin_y+64,7)
                      for x in range(origin_x,origin_x+64,7)]
            errors = []
            for shift in range(-56, 57):
                cost = 0
                for i in points:
                    a, b = p[i], p[i + W - shift]
                    cost += abs((a & 255) - (b & 255))
                    cost += abs(((a >> 8) & 255) - ((b >> 8) & 255))
                    cost += abs(((a >> 16) & 255) - ((b >> 16) & 255))
                errors.append(cost)
            best = min(errors)
            shift = errors.index(best) - 56
            # Ignore dim and ambiguous matches, including repeated floor tiles.
            if errors[56] < 12 * len(points) or not 3 <= abs(shift) <= 48:
                continue
            other = min(errors[:57] if shift>0 else errors[56:])
            if best * 2 < other:
                (positive if shift>0 else negative).append(shift)
    if len(positive)<8 or len(positive)<3*len(negative):
        raise ValueError(f'weak or reversed disparity: {len(positive)} positive / {len(negative)} negative')
    return len(positive),len(negative),sorted(positive)[len(positive)//2]


def screen(raw):
    p = unpack(raw)
    hashes, lit, different = [2166136261] * 2, [0, 0], 0
    for y in range(H):
        base = 2 * W * y
        for x in range(W):
            a, b = p[base + x] & 0xffffff, p[base + W + x] & 0xffffff
            different += a != b
            lit[0] += a != 0
            lit[1] += b != 0
            hashes[0] = ((hashes[0] ^ a) * 16777619) & 0xffffffff
            hashes[1] = ((hashes[1] ^ b) * 16777619) & 0xffffffff
    if min(lit) <= W * H // 2 or different <= W * H // 1000 or hashes[0] == hashes[1]:
        raise ValueError('missing or duplicated eye')
    positive, negative, shift = disparity(p)
    return dict(eye_rgb_fnv=[f'{v:08x}' for v in hashes], lit=lit,
                different=different, median_shift_px=shift, positive_blocks=positive, negative_blocks=negative,
                sha256=hashlib.sha256(raw).hexdigest())


def verify(client, log, probe, raw):
    first = result(log, client)
    pkg = 'org.gorevival.xr14.' + client + '/org.gorevival.xr14.PrismSurface'
    if (first['window'] != '2560x1440' or 'Loader negotiation result 0' not in log or
            'Window focus: FOCUSED' not in log or 'Prism state=5' not in log or
            'Displayed ' + pkg not in log):
        raise ValueError('missing runtime negotiation, focus or displayed Activity')
    focus = re.findall(r'mCurrentFocus=Window\{([^}]+)\}', probe)
    if (len(focus) != 2 or focus[0] != focus[1] or pkg not in focus[0].split() or
            not probe.rstrip().endswith('finished exit=0 signal=0')):
        raise ValueError('unconfirmed capture window')
    return dict(first_frame=first, later_capture=screen(raw))


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('client', choices=('gles','vulkan','dawn'))
    parser.add_argument('log', type=Path)
    parser.add_argument('probe', type=Path)
    parser.add_argument('raw', type=Path)
    a = parser.parse_args()
    print(json.dumps(verify(a.client, a.log.read_text(errors='replace'),
                            a.probe.read_text(errors='replace'), a.raw.read_bytes()), indent=2))
