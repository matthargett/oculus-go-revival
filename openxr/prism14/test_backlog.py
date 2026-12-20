# SPDX-License-Identifier: GPL-3.0-only
import unittest
from test_history import rows
from backlog import analyze, summary, SCAN

class QueueTest(unittest.TestCase):
    def test_ready_and_hold(self):
        log,s=rows()
        r=list(analyze(log,s))
        self.assertEqual([f['missed'] for f in r],[0,1])
        self.assertEqual([f['new_pair'] for f in r],[0,1])
        self.assertEqual([f['skipped_posts'] for f in r],[0,1])
        self.assertEqual(summary(r)['estimated_old_held_ticks'],1)
    def test_missing(self):
        log,s=rows()
        with self.assertRaises(ValueError):
            list(analyze('\n'.join(l for l in log.splitlines() if 'row 3 ' not in l),s))
    def test_ready_during_prior_latch(self):
        log,s=rows()
        r=list(analyze(log.replace(str(10*SCAN-20),str(9*SCAN-10)),
                       s.replace(str(10*SCAN-20),str(9*SCAN-10))))
        self.assertEqual(summary(r)['next_ready_at_previous_latch'],1)
    def test_conflict(self):
        log,s=rows()
        with self.assertRaises(ValueError):
            list(analyze(log.replace(' -1 -2 -2 -2',' -1 123 -2 -2'),s))

if __name__=='__main__':unittest.main()
