#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""Build private GPU vertices from the owner's Pacific v6 calibration."""
import argparse
import os
from pathlib import Path
import struct
import sys


def lattice(data):
    sys.path.insert(0, os.environ.get('PACIFIC_OPTICS_DIR', str(Path(os.environ['REPO']) / 'platform/pacific/linux44')))
    from optics import vertices
    # A file row is 33 vertices for each eye. Preserve the three color pairs
    # in their native tangent units, with +x to the right and +y down.
    raw = list(struct.iter_unpack('<6f', vertices(data)))
    meshes = [[(x/32., y/32.) + raw[y*66 + e*33 + x]
               for y in range(33) for x in range(33)] for e in range(2)]
    indices = []
    for y in range(32):
        for x in range(32):
            i = y*33 + x
            indices.extend((i, i+1, i+33, i+33, i+1, i+34))
    for eye in meshes:
        for j in range(0, len(indices), 3):
            a, b, c = (eye[i] for i in indices[j:j+3])
            for k in (2, 4, 6):
                cross = ((b[k]-a[k])*(c[k+1]-a[k+1]) -
                         (b[k+1]-a[k+1])*(c[k]-a[k]))
                if not cross > 0:
                    raise ValueError('folded calibration triangle')
    return meshes, indices


def header(data):
    meshes, indices = lattice(data)
    code = ['// Private calibration. Do not commit or redistribute.',
            '#pragma once', '#include <stdint.h>', 'namespace optics {',
            'struct Vertex { float pos[2], red[2], green[2], blue[2]; };',
            'static_assert(sizeof(Vertex)==8*sizeof(float), "optics vertex layout");',
            'static constexpr Vertex mesh[2][1089]={']
    for eye in meshes:
        code.append('{')
        for vertex in eye:
            # C++17 hex literals preserve binary32 exactly, including -0.
            pairs = ['{'+vertex[k].hex()+'f,'+vertex[k+1].hex()+'f}'
                     for k in range(0, 8, 2)]
            code.append('{'+','.join(pairs)+'},')
        code.append('},')
    code.extend(['};', 'static constexpr uint16_t indices[6144]={'])
    for j in range(0, len(indices), 24):
        code.append(','.join(map(str, indices[j:j+24]))+',')
    code.extend(['};', '} // namespace optics', ''])
    return '\n'.join(code)


def main():
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument('calibration', type=Path)
    p.add_argument('output', type=Path)
    args = p.parse_args()
    os.umask(0o077)
    with args.calibration.open('rb') as f:
        code = header(f.read(72+33*66*24+1))
    args.output.write_text(code, encoding='ascii')
    print('Validated both Pacific RGB meshes, 1089 vertices per eye and 6144 shared indices')


if __name__ == '__main__':
    main()
