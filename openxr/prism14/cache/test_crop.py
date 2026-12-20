# SPDX-License-Identifier: GPL-3.0-only
"""The default build must keep its old shader ABI and descriptor visibility."""
from pathlib import Path
import unittest
import warp

root = Path(__file__).resolve().parents[1]
lens = (root/'warp.py').read_text()
wsi = (root/'wsi.cpp').read_text()


def sources(uniforms):
    module = {'__name__':'test'}
    exec(compile(warp.shader(lens,uniforms), 'warp.py', 'exec'), module)
    return module['shader']


class Crop(unittest.TestCase):
    def test_interface(self):
        for vertex in (False,True):
            self.assertIn('flat ',sources(False)(True,vertex))
            text=sources(True)(True,vertex)
            self.assertNotIn('flat ',text)
            self.assertEqual(text.count('layout(std140,set=1,binding=0)'),1)
            self.assertIn('vec4 crop; vec4 q; int turn; float light;',text)
            self.assertIn('flat ',sources(True)(False,vertex))

    def test_visibility(self):
        token='stage|VK_SHADER_STAGE_FRAGMENT_BIT'
        self.assertNotIn(token,warp.apply(wsi))
        self.assertIn(token,warp.apply(wsi,True))
        self.assertNotIn('PACIFIC_UNIFORM_PROJECTION',warp.apply(wsi,True))
        self.assertIn('PACIFIC_UNIFORM_PROJECTION',warp.apply(wsi,True,True))

    def test_unknown_assignment(self):
        with self.assertRaises(ValueError):
            warp.shader(lens.replace('light = gain;', 'light = 0.;'),True)


if __name__=='__main__':
    unittest.main()
