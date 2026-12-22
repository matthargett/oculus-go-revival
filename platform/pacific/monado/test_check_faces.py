# SPDX-License-Identifier: GPL-2.0-only
import unittest

from check_faces import verify


class CheckFaces(unittest.TestCase):
    @staticmethod
    def sample(eye, x, y):
        # The three visible sectors meet at the forward ray at 120 degrees.
        if x + y < -abs(x - y) / (3 ** .5):
            return 137, 137, 224
        if x < y:
            return 0, 255, 137
        return 255, 0, 137

    def test_known_chart(self):
        report = verify(self.sample)
        self.assertEqual(report['rays'], 464)
        self.assertEqual(set(report['hits_per_face'][0]), set(range(6)))
        self.assertEqual(report['max_rgb_error'], 0)

    def test_reversed_eye(self):
        with self.assertRaises(ValueError):
            verify(lambda eye, x, y: self.sample(eye, -x if eye else x, y))

    def test_missing_overlay(self):
        with self.assertRaises(ValueError):
            verify(lambda eye, x, y: tuple(255 if c > 180 else 0 for c in self.sample(eye, x, y)))

    def test_missing_blue_sector(self):
        with self.assertRaises(ValueError):
            verify(lambda eye, x, y: self.sample(eye, x, max(0, y)))


if __name__ == '__main__':
    unittest.main()
