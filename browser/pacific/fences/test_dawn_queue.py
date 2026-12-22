# SPDX-License-Identifier: BSD-3-Clause
import unittest
from dawn_queue import samples, analyze
from dawn_submit import CALL


def batch(task, ctx, times, ticks):
    priority, ring = (4, 1) if ctx == 3 else (8, 2)
    snap, start, stop = ticks
    return [f" {task} [000] ...1 {t/1e6:.6f}: adreno_cmdbatch_{stage}: "
            f"ctx={ctx} ctx_prio={priority} ts=1 ticks={snap} time=0.{t} "
            f"start={start} retire={stop} rb_id={ring},"
            for stage, t in zip(("queued", "submitted", "retired"), times)]


class TestQueue(unittest.TestCase):
    def setUp(self):
        self.events = [dict(name='thread_name', args={'name': 'CrGpuMain'}, tid=1),
                       dict(name=CALL, tid=1, ts=100, tts=5, dur=1000, tdur=900, args={'bytes': 24})]
        self.lines = (batch("CrGpuMain-1", 1, (400, 500, 4200), (9600, 19200, 76800)) +
                      batch("OpenXrRenderLoo-2", 2, (1000, 1100, 5500), (21120, 76800, 96000)) +
                      batch("Warp-3", 3, (1700, 1900, 3200), (36480, 38400, 57600)))

    def test_nested_warp(self):
        result = analyze(self.events, self.lines, (10, 5600), 3)
        self.assertEqual(result['main_matched'], 1)
        self.assertEqual(result['cpu_minus_gpu']['residual_ms'], 0)
        group = result['groups_ms']['24/1-of-1']
        self.assertEqual(group['wire']['mean'], .3)
        self.assertEqual(group['wire_cpu_min']['mean'], .15)
        self.assertEqual(group['kgsl_queue_to_submit']['mean'], .1)
        self.assertEqual(group['ring_sample_to_start']['mean'], .5)
        self.assertEqual(group['elapsed_gpu']['mean'], 3)
        self.assertEqual(group['embedded_warp']['mean'], 1)
        self.assertEqual(group['gpu_less_embedded_warp']['mean'], 2)
        xr = result['groups_ms']['xr']
        self.assertEqual(xr['ring_sample_to_start']['mean'], 2.9)
        self.assertEqual(xr['ring_warp']['mean'], 1)
        self.assertEqual(xr['ring_other']['mean'], 1.9)
        self.assertEqual(xr['ring_uncovered']['mean'], 0)
        self.assertEqual(group['ring_uncovered']['mean'], .5)

    def test_nested_thread_clocks(self):
        self.events.append(dict(name='nested', tid=1, ts=400, tts=305))
        result = analyze(self.events, self.lines, (10, 5600), 3, skew=0)
        group = result['groups_ms']['24/1-of-1']
        self.assertEqual(group['wire_cpu_min']['mean'], .3)
        self.assertEqual(group['wire_cpu_max']['mean'], .3)
        self.assertEqual(group['stage_without_submission_cpu_min']['mean'], .3)
        self.events[-1]['tts'] = 306
        with self.assertRaises(ValueError):
            analyze(self.events, self.lines, (10, 5600), 3, skew=0)

    def test_clock_format_and_missing_samples(self):
        self.assertEqual(samples(self.lines)[1, 500], (9600, 500))
        for line in ('ticks=0', 'ticks=22222', 'no-clock=0'):
            lines = self.lines.copy()
            lines[1] = lines[1].replace('ticks=9600', line)
            with self.assertRaises(ValueError):
                analyze(self.events, lines, (10, 5600), 3)
        with self.assertRaises(ValueError):
            samples(2*self.lines)
        for ctx in (1, 2, 4):
            with self.assertRaises(ValueError):
                analyze(self.events, self.lines, (10, 5600), ctx)
