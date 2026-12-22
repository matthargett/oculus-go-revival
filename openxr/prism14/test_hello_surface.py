# SPDX-License-Identifier: GPL-2.0-only
import struct
import unittest

from hello_surface import check, W, H


def image(xr, dy=0, xl=-18):
    raw = bytearray(16+2*W*H*4)
    struct.pack_into('<4I', raw, 0, 2*W, H, 1, 1)
    for eye, dx in enumerate((xl, xr)):
        if dx is None:
            continue
        for row in range(-53, 53):
            y = H//2 + row + dy*eye
            x = W//2 + W*eye + dx - 54
            start = 16 + (y*2*W+x)*4
            raw[start:start+108*4] = b'\0\0\xff\xff' * 108
    return raw


# Toy lens centers displaced outward by 29 pixels. Correct stereo on this
# synthetic panel has negative panel disparity and positive source disparity.
MESHES = [[(0,)*6 + ((i/16 - 1) + bias/(W/2), j/16 - 1)
           for j in range(33) for i in range(33)] for bias in (29, -29)]


class HelloSurface(unittest.TestCase):
    def test_stereo(self):
        self.assertEqual(check(image(18), MESHES)['disparity_px'], 22)

    def test_peripheral_cubes(self):
        raw = image(18)
        for y in range(600, 700):
            offset = 16 + (y*2*W + 10)*4
            raw[offset:offset+40*4] = b'\0\0\xff\xff' * 40
        with self.assertRaisesRegex(ValueError, 'excess blue face area'):
            check(raw, MESHES)
        self.assertEqual(check(raw, MESHES, center_only=True)['disparity_px'], 22)
        for args in [(None,), (18, 8), (-18, 0, 18)]:
            with self.subTest(args=args), self.assertRaises(ValueError):
                check(image(*args), MESHES, center_only=True)

    def test_invalid(self):
        for args in [(None,), (-18,), (-18, 0, 18), (18, 8), (29, 0, -29)]:
            with self.subTest(args=args), self.assertRaises(ValueError):
                check(image(*args), MESHES)
        with self.assertRaisesRegex(ValueError, 'screencap'):
            check(image(18)[:-4], MESHES)


if __name__ == '__main__':
    unittest.main()
