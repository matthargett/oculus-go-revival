# SPDX-License-Identifier: GPL-3.0-only
import unittest
from sustained import sensors


class Sustained(unittest.TestCase):
    heat = "1 temp=600 online=0-3\n3 temp=620 online=0-3"
    hints = "\n".join(f"{t} 7 hints={n} rejected=0 expired=1 raised=1 kicks=1 "
                      "errors=0 clears=0 hz=315000000" for t,n in [(1,5),(2,76),(3,147)])

    def measure(self, heat=None, hints=None):
        return sensors(heat or self.heat, hints or self.hints, 0, 4_000_000_000)

    def test_sampled(self):
        r = self.measure()
        self.assertEqual(r['median_tsens_c'], 61)
        self.assertEqual(r['max_tsens_c'], 62)
        self.assertEqual(r['min_pwrlevel'], 7)
        self.assertEqual(r['counters']['hints'], 142)
        self.assertEqual(r['requested_hz'], {315000000:3})

    def test_reject_incomplete(self):
        for bad in [self.heat+'\nearly return', self.heat.replace('600','0')]:
            with self.assertRaises(ValueError):
                self.measure(heat=bad)
        for bad in [self.hints.splitlines()[0],self.hints.replace('147','2'),
                    self.hints.replace('2 7','2 6')]:
            with self.assertRaises(ValueError):
                self.measure(hints=bad)
