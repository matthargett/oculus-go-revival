# SPDX-License-Identifier: BSD-3-Clause
import unittest
from dawn_submit import analyze, CALL


def batch(tid, seq, q, s, r):
    return [f' CrGpuMain-{tid} [000] ...1 {t/1e6:.6f}: adreno_cmdbatch_{stage}: '
            f'ctx=1 ctx_prio=8 ts={seq} start=100 retire=19300'
            for stage, t in [('queued', q), ('submitted', s), ('retired', r)]]


class DawnSubmitTests(unittest.TestCase):
    def setUp(self):
        self.events = [
            dict(name='thread_name', args={'name': 'CrGpuMain'}, tid=1),
            dict(name=CALL, tid=1, ts=100, dur=1000, tdur=800, args={'bytes': 222})]
        # The other thread occupies part of the gap, including an overlap
        # with the first batch. A dependency-only batch does not count.
        self.lines = (batch(1, 1, 200, 210, 350) + batch(1, 2, 800, 810, 1200)
                      + batch(2, 3, 250, 300, 500) + batch(1, 0, 500, 500, 800))

    def test_overlap_and_lower_bound(self):
        result = analyze(self.events, self.lines, (10, 1500))
        self.assertEqual(result['joined'], 2)
        ms = result['groups'][0]['ms']
        self.assertEqual(ms['before_1_wall']['mean'], .6)
        self.assertEqual(ms['before_1_no_submitted']['mean'], .31)
        self.assertEqual(ms['before_1_cpu_lower_bound']['mean'], .4)
        self.assertEqual(ms['no_submitted']['mean'], .42)
        self.assertEqual(ms['batch_1_elapsed']['mean'], 1)

    def test_no_thread_clock_no_cpu_claim(self):
        del self.events[1]['tdur']
        ms = analyze(self.events, self.lines, (10, 1500))['groups'][0]['ms']
        self.assertNotIn('before_1_cpu_lower_bound', ms)

    def test_no_ambiguous_or_truncated_data(self):
        for events, lines in [(self.events, self.lines[1:-4]),
                              (self.events, self.lines+['LOST 1']),
                              (self.events, self.lines+self.lines),
                              (self.events, []),
                              (self.events+self.events, self.lines)]:
            with self.assertRaises(ValueError):
                analyze(events, lines, (10, 1500))
