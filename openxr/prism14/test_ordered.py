# SPDX-License-Identifier: GPL-2.0-only
import unittest
from check_ordered import verify, capture, pixel, W, H


def sample(eye, x, y):
    bg = (6, 11, 21)
    if x == 0:
        return bg
    if y > .55:
        return (185, 178, 61) if bool(eye) == (x > 0) else bg
    row = round(1-y/.32)
    if y > (1-row)*.32+.11:
        return (115,)*3 if x < 0 else (255,)*3
    return (((84, 36, 14), (10, 69, 88), (72, 32, 68)) if x < 0 else
            ((185, 77, 24), (20, 150, 189), (158, 67, 144)))[row]


class OrderedTest(unittest.TestCase):
    def test_accept(self):
        self.assertEqual(verify(sample)['probes'], 78)

    def test_reject(self):
        for source in [lambda e,x,y: sample(1-e,x,y),
                       lambda e,x,y: sample(e,-x,y),
                       lambda e,x,y: sample(e,x,-y),
                       lambda e,x,y: sample(e,abs(x),y),
                       lambda e,x,y: (0,0,0)]:
            with self.assertRaises(ValueError):
                verify(source)

    def test_inverse(self):
        mesh = [[0]*6+[x/16-1,y/16-1] for y in range(33) for x in range(33)]
        self.assertEqual(pixel(mesh, -9.5, 30.5), (W//2-10,H//2+30))

    def test_short_capture(self):
        with self.assertRaises(ValueError):
            capture(b'', [])
