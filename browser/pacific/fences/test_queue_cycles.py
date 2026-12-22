# SPDX-License-Identifier: BSD-3-Clause
import unittest
from queue_cycles import partition, STAGES
from test_flow import event


class TestPartition(unittest.TestCase):
    def setUp(self):
        token = 'OpenXrRenderLoop::WaitSyncToken'
        self.rows = [event('xrWaitFrame', 10), event('GetInputState', 20),
                     event('GetViewerPose', 30), event('OpenXrRenderLoop::SendFrameData', 40),
                     event('ExecuteRAFCallbacks', 50), event(token, 70, 'b'),
                     event(token, 90, 'e'), event('xrEndFrame', 100), event('xrWaitFrame', 120)]

    def test_disjoint_wall_and_gaps(self):
        wire = [(dict(ts=55, dur=30), [dict(queued=57), dict(queued=78)])]
        r = partition(self.rows, [(0, 51), (64, 72), (80, 120)], wire)
        self.assertEqual(r['complete'], 1)
        for group in (r['wall_ms'], r['uncovered_ms']):
            self.assertAlmostEqual(sum(group[k]['mean'] for k in STAGES), group['cycle']['mean'])
        self.assertEqual(r['uncovered_ms']['cycle']['mean'], .021)
        self.assertEqual(r['uncovered_ms']['callback']['mean'], .009)
        self.assertEqual(r['uncovered_ms']['callback_to_token']['mean'], .004)
        self.assertEqual(r['uncovered_ms']['token']['mean'], .008)
        self.assertEqual(r['uncovered_wire_to_second_queue_ms']['mean'], .015)

    def test_ambiguous_callback_or_clipped_cycle(self):
        for rows in (self.rows + [self.rows[4]], self.rows[:-1],
                     self.rows + [dict(self.rows[4], tid=3)]):
            with self.assertRaises(ValueError):
                partition(rows, [], [])
