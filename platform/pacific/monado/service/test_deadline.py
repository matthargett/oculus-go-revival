# SPDX-License-Identifier: MIT
import unittest

from deadline import report
from timing import W


def cycle(n, ready=-500000, late=0, status=0, source=1, sent=0, y_shift=0, dropped=False):
    p = 13900000
    edge = 127800000 + n * p
    wake = edge - 7750000
    desired = wake + 3000000
    w = W(6, n, n+2, 1, 90000000, 1, 1, 1, 1, wake+100000, desired+4000000,
          desired, edge-6600000, edge-5600000, edge-300000, 5500000,
          status, edge+ready, edge+1800000, edge+2100000, 0 if dropped else edge+p*(late+1))
    log = f'PacificM C {desired} {wake} {edge-2*p} {p} 0 {source}\n'
    if sent:
        log += f'PacificM Y {n} {edge+y_shift} 5500000 20000 150000 {sent} 0 0\n'
    return log + 'PacificM W ' + ' '.join(map(str, w)) + '\n'


def history(*ids):
    sf = 'SURFACE 1 SurfaceView[Monado](BLAST)#1\n'
    for i in ids:
        edge = 127800000 + i*13900000
        sf += f'{edge-5250000} {edge+13900000} {edge-500000}\n'
    return sf


class DeadlineTest(unittest.TestCase):
    def test_baseline(self):
        r = report(cycle(1) + cycle(2, ready=300000) + cycle(3, ready=300000, late=1) +
                   cycle(4, status=-2) + cycle(5, source=0))
        self.assertIsNone(r['hints'])
        self.assertEqual((r['active'], r['timed'], r['acquired']), (5, 4, 3))
        self.assertEqual((r['acquire_late'], r['presented_late']), (2, 1))
        self.assertEqual(r['submit_budget_ms'], [6.6]*4)
        self.assertEqual(r['edge_present_ms'], [13.9, 13.9, 27.8, 27.8])
        self.assertEqual(r['acquire_margin_ms'], [-0.3, -0.3, 0.5, 0.5])

    def test_observed_drop(self):
        log = cycle(1, sent=1) + cycle(2, ready=2100000, dropped=True) + cycle(3, sent=3)
        r = report(log, sf=history(1, 3))['display']
        self.assertEqual((r['long_intervals'], r['long_with_skips']), (1, 1))
        self.assertEqual(r['shown']['count'], 2)
        self.assertEqual(r['dropped']['count'], 1)
        self.assertEqual(r['dropped']['late_gt_1_5ms'], 1)
        self.assertEqual(r['dropped']['hint_bracketed'], 1)
        self.assertEqual(r['dropped']['residual_gt_2ms'], 1)
        with self.assertRaises(ValueError):
            report(log, sf=history(1, 3).replace('155600000', '155600001'))

    def test_missing_log_or_poll(self):
        log = cycle(1) + cycle(3) + cycle(4)
        for sf in [history(1, 3, 4), history(1) + history(3, 4)]:
            r = report(log, sf=sf)['display']
            self.assertEqual(r['dropped']['count'], 0)
            self.assertEqual(r['long_intervals'], 0)

    def test_sampled_counts(self):
        log = cycle(1, sent=1) + cycle(2) + cycle(73, sent=72)
        h = report(log)['hints']
        self.assertEqual(h['samples'], 2)
        self.assertEqual(h['accepted'], 71)
        self.assertEqual(h['missing_rows'], 70)
        self.assertEqual(h['accepted_per_id'], round(71/72, 6))
        self.assertEqual(h['edge_mismatches'], 0)
        self.assertEqual(h['interval_peak_ms'], [0.15]*4)
        self.assertEqual(report(log + cycle(145, sent=144, y_shift=10))['hints']['edge_mismatches'], 1)

    def test_window_and_rejections(self):
        log = cycle(1, sent=1) + cycle(73, sent=72)
        r = report(log + 'DirectAHB window=100000000,200000000 intervals=1 fps=70\n')
        self.assertEqual(r['active'], 1)
        self.assertIsNone(r['hints']['accepted_per_id'])
        with self.assertRaises(ValueError):
            report(log + cycle(74, sent=72))
        with self.assertRaises(ValueError):
            report(log + 'PacificM Y 1 2\n')
        with self.assertRaises(ValueError):
            report(log + 'PacificM window present=1\n' + cycle(99))


if __name__ == '__main__':
    unittest.main()
