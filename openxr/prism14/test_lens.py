#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""Host checks. Run with REPO and SHADER_TOOLS as in the graphics build."""
import os
from pathlib import Path
import struct
import subprocess
import tempfile
import unittest

import lens
import warp


def synthetic():
    # Simple polynomial fixture with distinct channels and a clipped border.
    data = bytearray(struct.pack('<8I4f6I', 0x56347806, 0, 0, 0, 0, 0, 32, 32,
                                 .0635, 0., .12096, .06804, 2560, 1440, 1024, 1024, 90, 90))
    for y in range(33):
        for x in range(66):
            dx = (x%33*40 - (608 if x<33 else 672))/810
            dy = (y*45 - 720)/810
            for k in (.65,.685,.72):
                scale = 1 + k*(dx*dx+dy*dy)
                data += struct.pack('<ff', scale*dx, scale*dy)
    return data


class LensTest(unittest.TestCase):
    def test_layout(self):
        data = synthetic()
        eyes, indices = lens.lattice(data)
        self.assertEqual(len(indices),6144)
        self.assertEqual(min(indices),0)
        self.assertEqual(max(indices),1088)
        self.assertEqual(indices[:6],[0,1,33,33,1,34])
        self.assertEqual(indices[-6:],[1054,1055,1087,1087,1055,1088])
        self.assertEqual(len(eyes),2)
        for e, eye in enumerate(eyes):
            self.assertEqual(len(eye),1089)
            for i, v in enumerate(eye):
                y,x = divmod(i,33)
                self.assertEqual(v[:2],(x/32,y/32))
                start = 72 + 24*(y*66+e*33+x)
                self.assertEqual(struct.pack('<6f',*v[2:]),data[start:start+24])

    def test_fold(self):
        data = synthetic()
        # Shear along both axes, still increasing X along rows and Y along
        # columns. The first triangle folds back over the adjacent one.
        _, y = struct.unpack_from('<2f',data,72+24)
        x, _ = struct.unpack_from('<2f',data,72+24*66)
        struct.pack_into('<f',data,72+24+4,y-.3)
        struct.pack_into('<f',data,72+24*66,x-.3)
        with self.assertRaisesRegex(ValueError,'folded calibration'):
            lens.lattice(data)

    def test_compile_shaders_and_headers(self):
        with tempfile.TemporaryDirectory() as td:
            tmp = Path(td)
            (tmp/'lens.h').write_text(lens.header(synthetic()))
            (tmp/'warp.h').write_text(warp.build(Path(os.environ['SHADER_TOOLS']),tmp))
            subprocess.run([os.environ.get('CXX','c++'),'-std=c++17','-x','c++','-fsyntax-only',
                            '-I',tmp,'-'],input=b"""
                #include "lens.h"
                #include "warp.h"
                static_assert(optics::vert[0]==0x07230203 && optics::frag[0]==0x07230203);
                static_assert(optics::vs[0]=='#' && optics::fs[0]=='#');
                static_assert(optics::mesh[0][0].pos[0]==0 && optics::mesh[1][1088].pos[1]==1);
                static_assert(optics::indices[6143]==1088);
            """,check=True)


if __name__ == '__main__':
    unittest.main()
