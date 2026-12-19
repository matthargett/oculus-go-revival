#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""Host checks for per-vertex RGB projection. Pass the owner's mesh optionally."""
import os
from pathlib import Path
import struct
import subprocess
import tempfile
import unittest

import lens
from test_lens import synthetic
import warp


class FastTest(unittest.TestCase):
    def test_guard(self):
        # Keep a monotonic peripheral pixel but break the color residual cap.
        fixture = synthetic()
        struct.pack_into('<f',fixture,72,struct.unpack_from('<f',fixture,72)[0]-.5)
        lens.lattice(fixture)
        with self.assertRaisesRegex(ValueError,'fast projection bounds'):
            warp.validate_fast_mesh(fixture)

    def test_bound(self):
        # Lipschitz constants and independent covariance bounds in FAST.md.
        s, d, m, h, k = .012, .93, 4.6, .1, .023
        z = 1-s*s-s*m
        du = d/z*(1+s*(m+s)/z)
        dt = k*s/z+h*s*s*d/(z*z)
        self.assertLess(1280*du*dt/(4*(1-h*s/z)),.105)

    def test_projection(self):
        tools = Path(os.environ['SHADER_TOOLS'])
        fixtures = [synthetic()]
        if os.environ.get('PACIFIC_MESH'):
            fixtures.append(Path(os.environ['PACIFIC_MESH']).read_bytes())
        with tempfile.TemporaryDirectory() as td:
            tmp = Path(td)
            (tmp/'warp.h').write_text(warp.build(tools,tmp,True))
            for data in fixtures:
                warp.validate_fast_mesh(data)
                (tmp/'lens.h').write_text(lens.header(data))
                subprocess.run([os.environ.get('CXX','c++'),'-std=c++17','-O3',
                                '-Wall','-Wextra','-Werror','-I',tmp,'test-fast.cpp',
                                '-o',tmp/'fast'],check=True)
                subprocess.run([tmp/'fast'],check=True)


if __name__=='__main__':
    unittest.main()
