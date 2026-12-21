# SPDX-License-Identifier: GPL-3.0-only
import unittest
from fence import analyze
from pending import summarize
from test_fence import sample


class PendingTest(unittest.TestCase):
    def setUp(self):
        self.data = analyze(*sample(), True)
        self.row, = self.data['gaps']

    def test_queue_overlap(self):
        self.row['missing'] = 2
        result = summarize(self.data)
        self.assertEqual((result['covered_gaps'], result['covered_slots']), (1, 2))
        self.assertEqual(result['producer_share_of_wait_pct'], 99.993)
        self.assertEqual(result['ms']['ready_minus_latch_group']['max'], 8.5)
        self.assertEqual(result['sampled_producer'], 1)

    def test_exclude_ambiguous_prior_or_queue(self):
        for flag, value in [('prior_ready', True), ('prior_unknown', True),
                            ('contiguous', False), ('pending_at_latch_group', False)]:
            with self.subTest(flag=flag):
                flags = dict(self.row['flags'], **{flag:value})
                result = summarize(dict(gaps=[dict(self.row, flags=flags)]))
                self.assertEqual(result['pending_gaps'], 1)
                self.assertEqual(result['covered_gaps'], 0)
                self.assertIsNone(result['ms']['warp_wait'])
                self.assertIsNone(result['producer_share_of_wait_pct'])

    def test_missing_latch_marker(self):
        del self.row['ms']['ready_minus_latch_group']
        self.row['flags']['pending_at_latch_group'] = False
        result = summarize(self.data)
        self.assertEqual(result['missing_latch_marker'], 1)
        self.assertEqual(result['pending_at_latch'], 0)

    def test_no_wait(self):
        self.row['ms'].update(warp_wait=0, producer_overlap=0, wait_outside_producer=0)
        self.assertIsNone(summarize(self.data)['producer_share_of_wait_pct'])
