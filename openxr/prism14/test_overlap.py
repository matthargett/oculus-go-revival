# SPDX-License-Identifier: GPL-3.0-only
import unittest
from fence import analyze
from present_overlap import classify,overlap
from test_fence import M,D,A,TICKET,sample
from test_present import A1,P

class OverlapTests(unittest.TestCase):
    def test_no_double_count(self):
        self.assertEqual(overlap(1,5,4,7),1)
        self.assertEqual(overlap(3,4,4,6),0)
        self.assertEqual(overlap(4,9,2,13),5)

    def test_long_gate(self):
        log,layer,trace=sample()
        log=log.replace(str(A.begin),str(A1.begin)).replace(f'enter={D+800000}',f'enter={D-14*M}')+'\n'+P
        f=analyze(log,layer,trace,True)
        result=classify(log,f)
        self.assertEqual(result['counts']['long_gate'],1)
        self.assertEqual(result['counts']['at_least_half'],0)
        row,=result['details']
        self.assertEqual(row['overlap_ms'],.74)
        self.assertEqual(row['overlaps'][0]['next_pending'],[2])
