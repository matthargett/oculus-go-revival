# SPDX-License-Identifier: MIT
import unittest

from pickup import pickups
from test_timing import event, row


class PickupTest(unittest.TestCase):
    def test_censors_future_source_and_separates_clear_from_warp(self):
        a, b, c = [event(n, s) for n, s in [(1, 5), (2, 20), (3, 20)]]
        t = a.pose
        log = row(a) + row(b) + row(c)
        log += f'PacificM F 2 1 10 {t-1} {t} {t+2}\n'  # Partly outside.
        log += f'PacificM F 2 2 11 {t+3} {t+4} {t+5}\n'
        log += f'PacificM F 2 3 20 {t+6} {t+7} {t+8}\n'
        log += f'PacificM F 2 4 21 {t+9} {t+10} {t+11}\n'
        log += f'PacificM H 11 20 {t+7} {t+8} 1\n'
        result, = pickups(log, b.pose-t)
        self.assertEqual(result['end_ns'], b.pose)
        self.assertEqual(result['fences'], 3)
        self.assertEqual(result['absent_from_warps'], 1)
        self.assertEqual(result['unresolved'], 1)
        self.assertEqual(result['cleared'], 1)
        self.assertEqual(result['held_source_in_warps'], 0)

    def test_reject_warp_gap(self):
        a, b = event(1, 5), event(3, 10)
        with self.assertRaisesRegex(ValueError, 'incomplete'):
            list(pickups(row(a) + row(b) + f'PacificM F 2 1 8 {a.pose} {a.pose+1} {a.pose+2}\n',
                         b.pose-a.pose))

    def test_gap_with_positive_evidence_for_every_fence(self):
        a, b = event(1, 5), event(3, 10)
        log = row(a) + row(b) + f'PacificM F 2 1 10 {a.pose} {a.pose+1} {a.pose+2}\n'
        result, = pickups(log, b.pose-a.pose)
        self.assertEqual(result['missing_warp_records'], 1)
        self.assertEqual(result['absent_from_warps'], 0)
