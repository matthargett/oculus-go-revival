# SPDX-License-Identifier: BSD-3-Clause
import unittest

from fence_report import report


def token(stage, time):
    return dict(name='OpenXrRenderLoop::WaitSyncToken', ts=time,
                ph=stage, pid=3, id2=dict(local='0x12'))


def batch(stage, us):
    return (f'CrGpuMain-17 [001] ...1 1.{us:06}: adreno_cmdbatch_{stage}: '
            'ctx=9 ctx_prio=8 ts=7 inflight=1 start=10 retire=38410')


class TestJoin(unittest.TestCase):
    def setUp(self):
        self.events = [token('e', 1000000), token('b', 1005000), token('e', 1015000)]
        self.lines = [batch('queued', 6000), batch('submitted', 8000), batch('retired', 12000)]

    def test_different_intervals(self):
        data = report(self.events, self.lines)
        self.assertEqual(data['token_ms'], [10, 10, 10])
        ctx, = data['contexts']
        self.assertEqual(ctx['before_submit_ms'], [2, 2, 2])
        self.assertEqual(ctx['submit_to_retire_ms'], [4, 4, 4])
        self.assertEqual(ctx['gpu_ms_per_token'], 2)

    def test_unusable_trace(self):
        for bad in ([], self.lines+['CPU:0 LOST 2 EVENTS'], self.lines[:2]):
            with self.assertRaises(ValueError):
                report(self.events, bad)
        with self.assertRaises(ValueError):
            report([token('b', 0), token('e', 1000)], self.lines)
