# SPDX-License-Identifier: MIT
import unittest

from overlay import sessions

BASE = 'PacificM C 1 2 3840 2160 1 1 1 1 35907 1 3'
LAYER = 'PacificM C 1 2 2560 1440 1 1 1 1 35907 1 3'
FAIL = 'chromium [FATAL:blink/xr_gpu_swap_chain.cc:177] Check failed: content_image_data.shared_image.'


def batch(codes, first=0):
    return 'PacificM R 1 2 ' + ' '.join(
        f'{c},{i},{i},{i},{i}' for i, c in enumerate(codes, first))


class TestOverlay(unittest.TestCase):
    def test_overlay_then_retry(self):
        cold, warm = list(sessions([
            BASE, batch('PWBAIRE'), LAYER, batch('BAIRE'),
            batch('BAAII', 6), batch('VSLLRE', 13), FAIL,
            batch('BRE', 30), BASE, LAYER, batch('BAIRE')]))
        self.assertTrue(cold['missing_image_check_seen'])
        self.assertEqual(cold['base_batches'], 1)
        self.assertEqual(cold['post_batches'], 2)
        self.assertEqual(cold['two_waits_one_release'], [2])
        self.assertEqual(cold['acquires_minus_releases'], 1)
        self.assertIsNone(cold['first_rebalance'])
        self.assertFalse(warm['missing_image_check_seen'])
        self.assertEqual(warm['two_waits_one_release'], [])

    def test_balances_and_ignores_other_clients(self):
        row, = sessions([LAYER, BASE, 'PacificM C 1 2 3 4 5 6',
                         LAYER.replace(' 1 2 ', ' 1 9 '), LAYER,
                         batch('BAAIIRE'), batch('BVRE', 15),
                         batch('BAAII', 25)])
        self.assertEqual(row['first_rebalance'], dict(batch=2, sequence='BVRE'))
        self.assertEqual(row['acquires_minus_releases'], 0)

    def test_refuse_unsupported_layer_or_broken_calls(self):
        for lines in [[BASE, LAYER, LAYER], [BASE, LAYER, 'PacificM R 1 2 B,1']]:
            with self.assertRaises(ValueError):
                list(sessions(lines))
