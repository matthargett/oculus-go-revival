# SPDX-License-Identifier: GPL-3.0-only
import unittest
from verify import verify

PREFIX = """Prism PrismColor swap=srgb writes=unorm
Prism Vulkan 1.1 native multiview enabled mask=3
Prism lighting=dual ssgi=6 volume=analytic
Prism eye=1280x1440 source=1280x1440 center=1.000
Prism PrismView eye=0 xyz=-0.031750,0.000000,0.000000
Prism PrismView eye=1 xyz=0.031750,0.000000,0.000000
Prism PrismConfig inner=1280 center=1.000 linear=0 check="""

CHECK = PREFIX + """1
Prism PrismCheck frame=7 row=820 detail=688,731 distinct=56 hash=124,123
Prism PrismCheck frame=14 row=720 detail=693,693 distinct=121 hash=578,482
Prism PrismCheck frame=20 row=820 detail=698,772 distinct=81 hash=110,144
Prism closed frames=30
"""

TIME = PREFIX + """0
Prism PrismWindow start_ns=10000000000
Prism PrismWindow end_ns=20000000000 intervals=300 ms=10000.000 fps=30.000 max_ms=77.930
Prism closed frames=451
"""


class Verify(unittest.TestCase):
    def test_pixels(self):
        self.assertEqual(verify(CHECK,1280,True)['distinct'],[56,121,81])
        for broken in [CHECK.replace('110,144','124,144'),CHECK.replace('110,144','110,123'),
                       CHECK.replace('distinct=56','distinct=0'),CHECK.replace('688','1'),
                       CHECK.replace('frame=14','frame=13')]:
            with self.assertRaises(ValueError):
                verify(broken,1280,True)

    def test_timing(self):
        self.assertEqual(verify(TIME,1280,False)['app_fps'],30)
        for broken in [TIME+'PrismCheck',TIME+TIME,TIME.replace('30.000','31.000'),
                       TIME.replace('intervals=300','intervals=500'),CHECK]:
            with self.assertRaises(ValueError):
                verify(broken,1280,False)
