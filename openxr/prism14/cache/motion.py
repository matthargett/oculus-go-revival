# SPDX-License-Identifier: GPL-3.0-only
"""Check for a frozen eye in two post-timing Prism captures at rest."""
import argparse
from pathlib import Path
import struct

W, H = 1280, 1440
LENGTH = 16 + 2*W*H*4


def centers(f):
    if len(f) != LENGTH:
        raise ValueError('expected Go RGBA8 raw capture')
    width, height, fmt, _ = struct.unpack_from('<4I', f)
    if fmt not in (1, 2) or (width, height) not in ((2*W, H), (H, 2*W)):
        raise ValueError('expected Go RGBA or RGBX capture')
    # The physical panel reads landscape (x,y) at portrait (H-1-y,x).
    # Sample green in each central half, where the rotating props sit.
    data = memoryview(f)[16:]
    out = []
    for eye in range(2):
        green = bytearray()
        for y in range(H//4, 3*H//4):
            x = eye*W+W//4
            index, step = (y*width+x, 1) if width==2*W else (x*H+H-1-y, H)
            begin = 4*index+1
            green.extend(bytes(data[begin:begin+4*step*(W//2):4*step]))
        out.append(green)
    return out


def changes(a, b):
    return [sum(abs(i-j)>8 for i,j in zip(x,y)) for x,y in zip(centers(a), centers(b))]


def check(counts):
    total = W*H//4
    for eye, value in enumerate(counts):
        if value <= total//200:
            raise ValueError('stale eye '+str(eye))
    if max(counts)>4*min(counts):
        raise ValueError('asymmetric motion')


def raw(path):
    with path.open('rb') as file:
        return file.read(LENGTH+1)


if __name__=='__main__':
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument('first', type=Path)
    parser.add_argument('second', type=Path)
    args=parser.parse_args()
    counts=changes(raw(args.first),raw(args.second))
    print(f'green_change_gt8 left={counts[0]} right={counts[1]} area={W*H//4}')
    try:
        check(counts)
    except ValueError as exc:
        parser.exit(1,str(exc)+'\n')
    print('PASS')
