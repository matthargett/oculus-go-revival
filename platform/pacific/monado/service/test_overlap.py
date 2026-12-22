# SPDX-License-Identifier: MIT
import unittest

from overlap import overlaps, parse_times
from timing import SCAN


class TestPollOverlap(unittest.TestCase):
    def test_resolution(self):
        t = parse_times('SURFACE 1.01 layer\n0 1 2\nSURFACE 2.91 layer\n')
        self.assertEqual(t, [(1010000000,1020000000),(2910000000,2920000000)])
        self.assertTrue(overlaps(t,1019000000))
        self.assertTrue(overlaps(t,1010000000-SCAN+1))
        self.assertFalse(overlaps(t,1010000000-SCAN))
        self.assertFalse(overlaps(t,1020000000))

    def test_precise(self):
        t = parse_times('3.00 3000000400 3000025432\n', True)
        self.assertTrue(overlaps(t,3000025000))
        self.assertFalse(overlaps(t,3000030000))
        with self.assertRaises(ValueError):
            parse_times('3.00 300000000 290000000\n', True)
