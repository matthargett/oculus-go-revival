# SPDX-License-Identifier: GPL-3.0-only
"""Check the private replay variants without an Android device."""
from pathlib import Path
import unittest
import warp

here = Path(__file__).resolve().parent
src = here.parent
base = src.parent / 'scene'


class Replay(unittest.TestCase):
    def test_layout(self):
        lens = warp.shader((src/'warp.py').read_text())
        self.assertIn('layout(std140,set=1,binding=0) uniform Warp',lens)
        self.assertNotIn('layout(push_constant)',lens)

    def test_warp_order(self):
        generated = warp.apply((src/'wsi.cpp').read_text())
        self.assertEqual(generated.count('r.valid=false;'),2)
        self.assertIn('#include "cache/warp-record.h"',generated)
        warp_path = (here/'warp-record.h').read_text()
        self.assertNotIn('ONE_TIME_SUBMIT',warp_path)
        order=['vkWaitForFences(', 'if(!replayRecord(', 'warp::late(',
               'd.uniforms.write(', 'if(!submit(', 'r.owner=f.fence']
        places=[warp_path.index(s) for s in order]
        self.assertEqual(places,sorted(places))
        self.assertIn('r.view[1]!=v[1].swapchain->views',warp_path)

    def test_corrupt_source(self):
        for f in (warp.shader, warp.apply):
            with self.assertRaises(ValueError):
                f('unexpected source')


if __name__ == '__main__':
    unittest.main()
