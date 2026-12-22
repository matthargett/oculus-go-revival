# SPDX-License-Identifier: MIT
import unittest

from leader import intervals, records, window, report
from test_stages import frame
from test_deadline import history


SAMPLE = '''sf=99
SL 0.090000 0 O S 110 90
SL 0.101000 1 W - 110 -1
SL 0.104000 0 I - 110 90
SL 0.107000 0 O R 110 90
SL 0.108000 2 I - 110 90
SL 0.112000 2 O S 110 90
SL 0.118000 1 W - 110 -1
'''


class TestLeader(unittest.TestCase):
    def test_clipped(self):
        pid, events = records(SAMPLE)
        self.assertEqual(pid,99)
        spans = intervals(events)
        indices = [s[0] for s in spans]
        r = window(spans, indices, 100000000, 114000000,
                   {0:[(0,1500)], 1:[(0,300),(109000000,1800)]})
        self.assertEqual(r['states_ns'], dict(running=7000000,sleep=3000000,
                                               wake_wait=3000000,preempted=1000000))
        self.assertEqual(r['cpu_ns'],{0:3000000,2:4000000})
        self.assertEqual(r['requested_khz_ns'],{1500:3000000,300:1000000,1800:3000000})
        self.assertEqual(r['wake_offsets_ns'], [1000000])
        self.assertEqual(r['max_wait_ns'],3000000)
        self.assertIsNone(window(spans, indices, 1, 99999999))

    def test_baseline(self):
        sample = SAMPLE + ('SL 0.130000 0 I - 110 90\nSL 0.147000 0 O R 110 90\n'
                           'SL 0.171000 0 I - 110 90\nSL 0.190000 0 O S 110 90\n')
        data = report(frame(1)+frame(2,True)+frame(3),history(1,3),sample)
        self.assertEqual(data['counts']['ordinary']['count'], 2)
        group = data['counts']['ready_by_previous']
        self.assertEqual((group['count'],group['runnable_over_5ms']), (1,1))

    def test_incomplete(self):
        for s in ('sf=1\n','[LOST 1 EVENTS]','sf=malformed'):
            with self.assertRaises(ValueError):
                records(SAMPLE+s)
        _, events = records(SAMPLE.replace('SL 0.101000 1 W - 110 -1\n',''))
        self.assertEqual(intervals(events)[0][2], 'unknown')
