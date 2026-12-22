# SPDX-License-Identifier: MIT
import unittest
from client import parse_calls, analyze
from timing import P


class ClientTest(unittest.TestCase):
    def setUp(self):
        self.log = """PacificM C 8 9 960 1080 2 1 1 1 35907 4 3
PacificM R 8 9 W,1,1000,1,100 B,1000,2000,100,200 I,3000,5000,300,400
PacificM R 8 9 E,12000000,13000000,200000,201000"""
        self.server = [P(1, 9, 10, 11, 1500, 12500000, 12700000, 15000000)]

    def test_exact_join(self):
        streams, chains = parse_calls(self.log)
        self.assertEqual(chains[0]['arrays'], 2)
        result = analyze(streams, self.server, 0, 17000000)
        self.assertEqual(result['matched'], 1)
        self.assertEqual(result['ms']['outside_wall']['mean'], 11.996)
        self.assertEqual(result['ms']['outside_cpu']['mean'], .2)
        self.assertEqual(result['ms']['gap_I_E_wall']['mean'], 11.995)

    def test_disjoint(self):
        for bad in (self.log.replace('B,1000', 'B,1600'),
                    self.log.replace('E,12000000', 'E,12600000'),
                    self.log.replace('8 9 E', '8 10 E')):
            streams, _ = parse_calls(bad)
            self.assertEqual(analyze(streams, self.server, 0, 17000000)['matched'], 0)

    def test_clock_feedback_is_separate(self):
        _, chains = parse_calls('PacificM C 9 8 0 13888889 0 0\n' + self.log)
        self.assertEqual(len(chains), 1)
        with self.assertRaises(ValueError):
            parse_calls('PacificM C 9 8 0 13888889 0 0 7\n' + self.log)

    def test_clock(self):
        with self.assertRaises(ValueError):
            parse_calls(self.log.replace('B,1000', 'B,990'))


if __name__ == '__main__':
    unittest.main()
