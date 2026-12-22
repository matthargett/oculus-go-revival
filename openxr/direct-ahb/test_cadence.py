# SPDX-License-Identifier: GPL-3.0-only
import unittest
from cadence import clock_window


class TestClocks(unittest.TestCase):
    def window(self, middle="2.00 315000000 0 0"):
        return clock_window("0.90 133000000 0 0\n1.40 315000000 0 0\n" +
                            middle + "\n2.55 315000000 0 0\n3.10 133000000 0 0",
                            1_000_000_000, 3_000_000_000)

    def test_trim(self):
        r = self.window()
        self.assertEqual(r["single_uncapped_hz"], 315000000)
        self.assertEqual(r["hz_counts"], {315000000: 3})
        self.assertEqual(r["max_gap_ms"], 600)

    def test_no_false_match(self):
        for row in ["2 133000000 0 0", "2 315000000 1 0", "2 315000000 0 2",
                    "1.42 315000000 0 0"]:
            self.assertIsNone(self.window(row)["single_uncapped_hz"])

    def test_corrupt_input(self):
        for row in ["1.40 315000000 0 0", "1.20 315000000 0 0", "2 0 0 0",
                    "2 315000000 na 0"]:
            with self.assertRaises(ValueError):
                self.window(row)
