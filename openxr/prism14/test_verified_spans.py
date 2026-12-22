# SPDX-License-Identifier: GPL-3.0-only
import unittest

from test_deadlines import capture
from deadlines import report
from verified_spans import verified_spans


class TestSpans(unittest.TestCase):
    def test_one_missing(self):
        log, timeline, trace = capture()
        lines = timeline.splitlines()
        p = lines[4].split()[1]
        lines[4] = f'1 {p} 1'
        with self.assertRaises(ValueError):
            report(log,'\n'.join(lines))
        r = verified_spans(log,'\n'.join(lines),trace)
        self.assertEqual((r['verified_rows'],r['layer_rows']),(2,3))
        self.assertEqual(r['excluded']['of_which_desired_equals_ready'],1)
        self.assertEqual((r['verified_missing_slots'],r['full_layer_missing_slots']),(0,1))

    def test_whole_trace_gpu(self):
        log, timeline, trace = capture()
        expected = report(log, timeline, trace)['trace']['gpu']
        bad = timeline.splitlines()
        bad[4] = '1 ' + bad[4].split()[1] + ' 1'
        result = verified_spans(log, '\n'.join(bad), trace)
        self.assertEqual(result['whole_trace_gpu'], expected)
        self.assertNotIn('gpu', result['spans'][0]['trace'])
        self.assertNotIn('whole_trace_gpu', verified_spans(log, timeline))

    def test_exact(self):
        r = verified_spans(*capture())
        self.assertEqual(r['verified_rows'],3)
        self.assertEqual(r['verified_missing_slots'],1)
        self.assertEqual(len(r['spans']),1)
