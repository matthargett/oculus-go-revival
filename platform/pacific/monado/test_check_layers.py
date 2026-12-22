# SPDX-License-Identifier: GPL-2.0-only
import unittest

import check_layers as check


class Layers(unittest.TestCase):
    def setUp(self):
        self.ref = {(eye, x, y): color for eye, x, y, kind, color in check.probes()}

    def sample(self, eye, x, y):
        return self.ref[eye, x, y]

    def test_targets(self):
        self.assertEqual(len(self.ref), 504)
        self.assertEqual(check.verify(self.sample)['max_rgb_error'], 0)
        self.assertEqual(self.sample(0, 0, 0), (44, 60, 80))
        self.assertEqual(self.sample(1, -.185, .32), (156, 105, 66))
        self.assertEqual(self.sample(1, .185, .32), (222, 149, 87))
        self.assertEqual(self.sample(1, .16, .64), (222, 217, 134))

    def test_duplicated_eye(self):
        with self.assertRaisesRegex(ValueError, 'marker'):
            check.verify(lambda eye, x, y: self.sample(0, x, y))

    def test_wrong_order_and_upside_down(self):
        with self.assertRaisesRegex(ValueError, 'body'):
            check.verify(lambda e, x, y: self.sample(e, abs(x), y) if y == .32 else self.sample(e, x, y))
        with self.assertRaisesRegex(ValueError, 'cap'):
            check.verify(lambda e, x, y: self.sample(e, x, 0 if y == .119 else y))

    def test_bad_probe(self):
        for kind in ('body', 'cap', 'gap', 'marker'):
            e, x, y, _, _ = next(p for p in check.probes() if p[3] == kind)
            correct = self.ref[e, x, y]
            self.ref[e, x, y] = (0, 0, 0)
            with self.assertRaisesRegex(ValueError, kind):
                check.verify(self.sample)
            self.ref[e, x, y] = correct

    def test_sky_border(self):
        self.assertTrue(check.sky_edge(.997, 36, 42, 0))
        self.assertTrue(check.sky_edge(1.0004, 6, 11, 2))
        self.assertFalse(check.sky_edge(.99, 36, 42, 0))     # interior
        self.assertFalse(check.sky_edge(1.01, 36, 42, 0))    # outside
        self.assertFalse(check.sky_edge(.997, 42, 36, 0))    # darker
        self.assertFalse(check.sky_edge(.997, 36, 255, 1))   # adjacent green face
        self.assertFalse(check.sky_edge(.997, 0, 79, 2))     # full replacement

    def test_format_and_pair_guards(self):
        with self.assertRaises(ValueError):
            check.capture(bytes(16), None)
        with self.assertRaisesRegex(ValueError, 'GLES/Vulkan'):
            check.compare(bytes(20), bytes(16) + bytes((0, 4, 0, 0)))
        self.assertEqual(check.compare(bytes(20), bytes(19) + b'\xff')['changed'], 0)
        with self.assertRaisesRegex(ValueError, 'missing cylinder'):
            check.curved(bytes(20), bytes(20), None)


if __name__ == '__main__':
    unittest.main()
