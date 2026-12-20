# SPDX-License-Identifier: GPL-3.0-only
import unittest
from attribution import PC, LR, groups, rows


def counters():
    lines = ['PMU begin app=vulkan ns=0',
             'PMU task target=vulkan tid=10 comm=Thread-2',
             'PMU task target=vulkan tid=20 comm=PrismWarp',
             'PMU rings records=16 lost=0 skipped=0 bad=0 throttle=0']
    for tid,times in [(10,[1,10,11,12,20,21,22,31]),(20,[1,12,13,15,22,23,24,31])]:
        for ns in times:
            lines.append(f'PMU fault ns={ns} tid={tid} major=0 pc={PC} lr={LR}')
    return '\n'.join(lines+['PMU end app=vulkan ns=40'])


def history():
    return '\n'.join(f'PacificXR XR_HISTORY row {i} {i} {10*i} {10*i+1} {10*i+4} {10*i+6}'+12*' 0' for i in range(1,4))


class Temporal(unittest.TestCase):
    def test_ranges(self):
        result = rows(counters(),history())
        self.assertEqual(result['scene']['faults_per_interval'],{3:2})
        self.assertEqual(result['warp']['faults_per_interval'],{3:2})
        self.assertEqual(result['site_events'],16)
        self.assertEqual(rows(counters(),history(),lr='other')['site_events'],0)
        self.assertEqual(groups([1,9,10,11],[(5,10)])['faults_per_interval'],{1:1})

    def test_invalid(self):
        for broken in ('lost=0','bad=0','throttle=0','skipped=0'):
            with self.assertRaises(ValueError):
                rows(counters().replace(broken,broken[:-1]+'1'),history())
        with self.assertRaises(ValueError):
            rows(counters(),history()+'\n'+history())
        with self.assertRaises(ValueError):
            groups([0,16],[(3,7),(6,11)])


if __name__=='__main__':
    unittest.main()
