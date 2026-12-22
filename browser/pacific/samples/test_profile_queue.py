# SPDX-License-Identifier: BSD-3-Clause
import json
import unittest

from profile_queue import analyze, read


def frames():
    rows = []
    for i, start in enumerate((0, 8, 20, 28)):
        rows.append([i, start, start+1, start+2, start+3, start+4, start+18,
                     start, start+1, start+1, start+4, start+4, start+7])
    return rows


class TestQueue(unittest.TestCase):
    def test_disjoint_timelines(self):
        report = analyze(frames())
        self.assertEqual(report['blocked_requests'], 2)
        self.assertEqual(report['ms']['slot_gate']['mean'], 4)
        self.assertEqual(report['ms']['available_to_request']['mean'], 2)
        self.assertEqual(report['ms']['ripple']['mean'], 1)
        self.assertEqual(report['ms']['left']['mean'], 3)
        self.assertEqual(report['ms']['right']['mean'], 3)
        self.assertEqual(report['ms']['gpu_between_frames']['mean'], 2.3333)
        self.assertEqual(report['cpu_minus_gpu_per_interval_ms'], 0)

    def test_js_only(self):
        rows = [r[:7] for r in frames()]
        g = dict(mode='queue-timing', samples=4, attempts=4, trace=rows, invalid=0)
        data = dict(queueTiming=g, checks=dict(ok=True), packed=dict(timing=dict(peak=2)),
                    variant='diagnostic-lod-benchmark-1-bundle-original-two-combined-queue-timing')
        prefix = '123 control-only webgpu/input-selection-benchmark.html '
        self.assertEqual(read(prefix+json.dumps(data)), (rows, 2, 2))
        result = analyze(rows)
        self.assertNotIn('ripple', result['ms'])
        phases=result['complete_intervals_ms'].copy()
        total=phases.pop('js_submit_interval')
        self.assertTrue(all(part['n']==total['n'] for part in phases.values()))
        self.assertAlmostEqual(sum(part['mean'] for part in phases.values()),total['mean'])
        self.assertEqual(result['blocked_requests'], 2)
        for k,v in result['ms'].items():
            self.assertEqual(v, analyze(frames())['ms'][k])
        data['gpuPass'] = g
        with self.assertRaises(ValueError):
            read(prefix+json.dumps(data))

    def test_three_slots(self):
        rows=frames()
        for r in rows:
            r[6]+=8
        report=analyze(rows, depth=3)
        self.assertEqual(report['blocked_requests'], 1)
        self.assertEqual(report['ms']['slot_gate']['mean'], 2)
        with self.assertRaises(ValueError):
            analyze(rows, depth=2)

    def test_gpu_pause(self):
        rows = frames()
        for r in rows[2:]:
            for j in range(1, 7):
                r[j] += 20
        result = analyze(rows, 0, 0)
        self.assertIsNone(result['continuous_submit_to_first'])
        self.assertEqual(result['pausable_submit_to_first']['min_ms']['mean'], 0)
        self.assertEqual(result['pausable_submit_to_first']['max_ms']['mean'], 9)
        self.assertEqual(result['cpu_minus_gpu_per_interval_ms'], 6.6667)

    def test_no_cherry_picking(self):
        for col, value in [(0, 10), (1, 14), (6, float('nan')), (7, -10), (9, 1), (7, None)]:
            rows = frames()
            rows[2][col] = value
            with self.subTest(col=col, value=value), self.assertRaises(ValueError):
                analyze(rows)
        g = dict(mode='profile-queue', samples=4, attempts=4, trace=frames(), invalid=0)
        data = dict(gpuPass=g, checks=dict(ok=True), packed=dict(timing=dict(peak=2)),
                    variant='diagnostic-lod-benchmark-1-bundle-original-two-profile-queue')
        prefix = '123 control-only webgpu/input-selection-benchmark.html '
        self.assertEqual(read(prefix+json.dumps(data)), (frames(), 2, 2))
        g['attempts'] = 5
        with self.assertRaises(ValueError):
            read(prefix+json.dumps(data))
