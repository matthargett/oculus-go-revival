# SPDX-License-Identifier: MIT
import unittest

from timing import P
from turnaround import split


def event(number, begin, delivered):
    return P(number, 0, 0, 0, begin * 1000000, delivered * 1000000, 0, 0)


class TestTurnaround(unittest.TestCase):
    def test_cost_and_gap(self):
        counts = split([event(3, 1, 5), event(4, 6, 9), event(5, 13, 14)])
        self.assertEqual(counts['intervals'], 2)
        self.assertEqual(counts['cycle_ms']['mean'], 6)
        self.assertEqual(counts['begin_to_delivery_ms']['mean'], 3.5)
        self.assertEqual(counts['delivery_to_begin_ms']['mean'], 2.5)

    def test_missing(self):
        counts = split([event(1, 1, 2), event(3, 7, 9)])
        self.assertEqual(counts['skipped'], 1)
        self.assertIsNone(counts['cycle_ms'])

    def test_overlap(self):
        with self.assertRaises(ValueError):
            split([event(1, 1, 8), event(2, 7, 9)])
