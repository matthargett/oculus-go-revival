# SPDX-License-Identifier: BSL-1.0
"""Exercise the seam tap and the hardware border independently."""
import unittest

from test_subimage import linear, sample


def seam(pixels, local, right, flipped):
    width, height = len(pixels[0]), len(pixels)
    u, v = (right + local[0]) * .5, 1 - local[1] if flipped else local[1]
    edge = .5 + (.5 if right else -.5) / width
    at = max(u, edge) if right else min(u, edge)
    weight = max(0., 1 - abs(u - at) * width)
    return linear(pixels, (at, v), (0, 0, width, height)) * weight


class AtlasTests(unittest.TestCase):
    def test_active_and_flipped_sample_footprints(self):
        # Test each color channel separately. Include single-texel eyes,
        # coordinates outside the atlas and subpixel distances from all edges.
        for w, h in ((2, 1), (10, 7), (2560, 3)):
            pixels = [[1 + (11 * x + 13 * y) % 251 for x in range(w)]
                      for y in range(h)]
            for right in (0, 1):
                for flip in (0, 1):
                    post = (right * .5, flip, .5, 1 - 2 * flip)
                    for x in (0, .5, 1):
                        for dx in (-2, -1, -.625, -.25, 0, .25, .625, 1, 2):
                            for y in (-2, -.125, 0, .1, .5, .95, 1, 1.125, 2):
                                uv = x + 2 * dx / w, y
                                self.assertAlmostEqual(
                                    seam(pixels, uv, right, flip),
                                    sample(pixels, uv, post), places=8)

    def test_adjacent_eye_never_contributes(self):
        for right in (0, 1):
            pixels = [[right, right, 1 - right, 1 - right]]
            for x in range(-100, 200):
                self.assertEqual(seam(pixels, (x / 100, .5), right, False), 0)


if __name__ == '__main__':
    unittest.main()
