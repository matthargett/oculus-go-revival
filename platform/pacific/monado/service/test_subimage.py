# SPDX-License-Identifier: BSL-1.0
"""Verify subimage filtering against a separate black-bordered texture."""
import math
import unittest


def taps(u, width):
    x = u*width-.5
    i = math.floor(x)
    return (i, 1-(x-i)), (i+1, x-i)


def linear(pixels, uv, rect):
    x0, y0, x1, y1 = rect
    return sum(wx*wy*pixels[y][x]
               for x, wx in taps(uv[0], len(pixels[0]))
               for y, wy in taps(uv[1], len(pixels))
               if x0 <= x < x1 and y0 <= y < y1)


def sample(pixels, local, post):
    # Mirror the normalized UV domain generated in mesh.vert.
    w, h = len(pixels[0]), len(pixels)
    uv, weight = [], 1.
    for q, a, extent, size in zip(local, post[:2], post[2:], (w, h)):
        b = a+extent
        lo = (round(min(a, b)*size)+.5)/size
        hi = (round(max(a, b)*size)-.5)/size
        v = a+q*extent
        at = min(hi, max(lo, v))
        uv.append(at)
        weight *= max(0., 1-abs(v-at)*size)
    return linear(pixels, uv, (0, 0, w, h))*weight


class TestProjection(unittest.TestCase):
    def test_packed_and_flipped(self):
        w, h = 10, 7
        pixels = [[10*y+x+1 for x in range(w)] for y in range(h)]
        for rect in ((0, 0, 5, 7), (5, 0, 10, 7), (2, 1, 7, 6), (3, 4, 4, 5)):
            x0, y0, x1, y1 = rect
            for ya, yb in ((y0, y1), (y1, y0)):
                post = x0/w, ya/h, (x1-x0)/w, (yb-ya)/h
                for i in range(-7, 27):
                    for j in range(-7, 27):
                        local = i/20, j/20
                        uv = (x0+local[0]*(x1-x0))/w, (ya+local[1]*(yb-ya))/h
                        expected = linear(pixels, uv, rect)
                        self.assertAlmostEqual(sample(pixels, local, post), expected)

    def test_solid_eye_does_not_bleed(self):
        atlas = [[0, 0, 1, 1]]
        self.assertEqual(linear(atlas, (.5, .5), (0, 0, 4, 1)), .5)
        self.assertEqual(sample(atlas, (1., .5), (0., 0., .5, 1.)), 0.)
        self.assertEqual(sample(atlas, (1.1, .5), (0., 0., .5, 1.)), 0.)
        self.assertEqual(sample(atlas, (0., .5), (.5, 0., .5, 1.)), .5)
