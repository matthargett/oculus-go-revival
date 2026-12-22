# SPDX-License-Identifier: BSD-3-Clause
import unittest

from dawn_budget import budget, cost, model
from dawn_submit import CALL


class BudgetTests(unittest.TestCase):
    def test_interval_union_on_both_clocks(self):
        row = dict(ring=2, priority=8, start=1000, stop=20200, ticks=19200,
                   submitted=500, retired=1500)
        inner = dict(ring=1, priority=4, start=1000, stop=5800, retired=1000)
        clocks = [inner, inner, dict(inner, start=5000, stop=10600),
                  dict(inner, start=10700, stop=15000, retired=1501),
                  dict(inner, start=10700, stop=20500),
                  dict(inner, start=10700, stop=15000, priority=8),
                  dict(inner, start=10700, stop=15000, ring=2)]
        self.assertEqual(cost(row, clocks), .5)

    def test_overlapping_cpu_cannot_buy_more_gpu_time(self):
        result = model(dict(warp=[4], render=[18], submit=[2]), 75, 35)
        self.assertEqual(result['mean']['no_idle_fps'], 35)
        self.assertEqual(result['mean']['excess_ms'], 0)
        with self.assertRaises(ValueError):
            model(dict(warp=[], submit=[2]), 72, 37)

    def test_include_only_queues_in_requested_window(self):
        events = [dict(name='thread_name', args={'name': 'CrGpuMain'}, tid=5),
                  dict(name=CALL, tid=5, ts=200, dur=40, args={'bytes': 2520}),
                  dict(name=CALL, tid=5, ts=260, dur=40, args={'bytes': 848})]
        lines = []
        for n, (owner, ctx, t) in enumerate([
            ('CrGpuMain', 1, 10), ('CrGpuMain', 1, 210), ('CrGpuMain', 1, 230),
            ('CrGpuMain', 1, 270), ('OpenXrRenderLoo', 2, 300),
            ('OpenXrRenderLoo', 2, 400), ('Thread', 3, 500)
        ], 1):
            for i, phase in enumerate(('queued', 'submitted', 'retired')):
                lines.append(f' {owner}-5 [000] ...1 {(t+i)/1e6:.6f}: '
                             f'adreno_cmdbatch_{phase}: ctx={ctx} ctx_prio=8 '
                             f'ts={n} start=10 retire=19210 rb_id=2')
        result = budget(events, lines, (0, 550), 3, .1)
        self.assertEqual(result['other_gpu_main'], 0)
        self.assertEqual(result['representative']['mean']['app_ms'], 4)
        self.assertEqual(result['all_per_xr']['app_ms'], 2.5)
        with self.assertRaises(ValueError):
            budget(events, lines, (0, 550), 1, .1)
