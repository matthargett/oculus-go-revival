# SPDX-License-Identifier: MIT
import unittest
from missed import report
from test_deadline import history, cycle
from test_stages import frame


class TestMissed(unittest.TestCase):
    def test_historic_display_and_drop(self):
        log = (cycle(1)+cycle(2,late=1)+cycle(3,dropped=True)+cycle(4))
        r = report(log, history(1,2,4).replace('169500000', '183400000'))
        self.assertEqual(r['missing_scans'], 1)
        self.assertEqual(r['immediate_drops'], 0)
        self.assertEqual(r['events'][0]['bucket'], 'ready')
        self.assertTrue(r['events'][0]['successor_dropped'])
        self.assertEqual(r['events'][0]['acquire_margin_vs_previous_ns'], 500000)
        self.assertEqual(r['ordinary_latched'], 2)

    def test_historic_no_edge(self):
        r = report(cycle(1)+cycle(2,source=0,dropped=True)+cycle(3), history(1,3))
        self.assertEqual(r['events'][0]['bucket'], 'unknown')
        self.assertNotIn('acquire_margin_ns', r['events'][0])

    def test_intervening_lost_log(self):
        r = report(cycle(1)+cycle(3)+cycle(4), history(1,3,4))
        self.assertEqual((r['missing_scans'], r['dropped']), (0,0))

    def test_return_bound(self):
        log = frame(1)+frame(2,True)+frame(3)
        # Acquire 2.1 ms late with an otherwise normal warp.
        log = log.replace('155100000 157400000', '157700000 157400000')
        r = report(log,history(1,3))
        e = r['events'][0]
        self.assertEqual(e['bucket'], 'submit_acquire_minus_gpu')
        self.assertEqual(e['after_return_lower_bound_ns'], 2900000)
        self.assertEqual(e['host_ns'], 300000)
        self.assertEqual(e['host_wall_minus_cpu_ns'], 200000)
        with self.assertRaises(ValueError):
            report(log.replace('Z 2', 'Z 4'), history(1,3))
