# SPDX-License-Identifier: GPL-3.0-only
import unittest
from fence import callbacks,analyze
from test_fence import D,M,sample


class CallbackTest(unittest.TestCase):
    def setUp(self):
        self.trace = f'KF 0.{D+6*M} R 7 10\nKF 0.{D+23800000} F 7 10\n'
        self.status = 'kgsl_fence trace=1 reg=1 fire=1 seen=20 bytes=%d omitted=0\n'
    def test_match(self):
        log,timeline,trace = sample()
        report = analyze(log,timeline,trace+'\n'+self.trace,True,self.status%len(self.trace),1)
        gap, = report['gaps']
        self.assertEqual(gap['ms']['fire_minus_retire'],.1)
        self.assertEqual(gap['ms']['ready_minus_fire'],.2)
    def test_coverage(self):
        with self.assertRaises(ValueError):
            callbacks(self.trace,self.status%0,1)
        with self.assertRaises(ValueError):
            callbacks(self.trace,self.status%len(self.trace),2)
        self.assertFalse(callbacks(self.trace,self.status.replace('omitted=0','omitted=1')%len(self.trace),1)[0])
        self.assertFalse(callbacks(self.trace*2,self.status%(2*len(self.trace)),1)[0])
        self.assertFalse(callbacks(self.trace,self.status.replace('fire=1','fire=0')%len(self.trace),1)[0])
