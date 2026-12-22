# SPDX-License-Identifier: MIT
import unittest
from prebegin import report
from test_stages import frame


class TestPrebegin(unittest.TestCase):
    log = (frame(1)+'PacificM B 1 141500000 500000 450000 4 0 1 0\n'+
           frame(2)+'PacificM B 2 0 0 0 0 0 0 1\n')

    def test_early_and_fallback(self):
        d = report(self.log)
        self.assertEqual((d['active'], d['attempted'], d['failures']), (2,1,0))
        self.assertEqual(d['consumed']['count'], 1)
        self.assertEqual(d['fallback']['count'], 1)
        self.assertEqual(d['prepare_minor'], 4)
        self.assertEqual(d['prepare_ms'], [.5]*4)

    def test_slack(self):
        result = report(self.log)
        self.assertEqual(result['estimated_slack_ms'], [5.85]*4)
        self.assertEqual(result['overruns'], [])
        late = self.log.replace('141500000', '147400000')
        self.assertEqual(report(late)['overruns'][0]['late_ns'], 50000)

    def test_partial(self):
        for old, new, expected in [('B 2', 'M 2', {2:['B']}), ('Z 1', 'M 1', {1:['Z']})]:
            d = report(self.log.replace(old,new), allow_partial=True)
            self.assertEqual((d['active'],d['measured'],d['missing']), (2,1,expected))
        text = self.log.replace('B 1','M 1')+frame(3)+'PacificM B 3 0 0 0 0 0 0 0\n'
        self.assertEqual(report(text,True)['missing'], {1:['B'], 2:['previous']})
        with self.assertRaises(ValueError):
            report(self.log.replace('4 0 1 0','4 0 0 0'),True)
        with self.assertRaises(ValueError):
            report(self.log.replace('B 1','M 1'),True)

    def test_temporal_boundaries(self):
        for text in ('1000','150000000'):
            with self.assertRaises(ValueError):
                report(self.log.replace('141500000', text))
        for old, new in (('B 1','B 2'),('4 0 1 0','4 0 0 0'),('B 2','M 2')):
            with self.assertRaises(ValueError):
                report(self.log.replace(old, new))
