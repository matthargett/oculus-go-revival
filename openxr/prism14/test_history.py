# SPDX-License-Identifier: GPL-3.0-only
import unittest
from history import SCAN, Frame, join, trace

def rows():
    log=[]
    s=['LAYER=org.gorevival.xr14.vulkan/test.PrismSurface#1','SF_BEGIN']
    for i,pair,tick in ((1,4,10),(2,4,11),(3,5,12),(4,6,13)):
        p=SCAN*tick
        f=Frame(i,pair,p-5*SCAN,p-4*SCAN,p-3*SCAN,p-2*SCAN,p-SCAN-10,SCAN,
                0,p-2*SCAN,p-SCAN-20,p-SCAN,p-SCAN+10,p-SCAN+10,-1,p if i<3 else -2,-2,-2)
        log.append('PacificXR XR_HISTORY row '+' '.join(map(str,f)))
        if i!=3:
            s.append(f'{p-2*SCAN} {p} {f.ready}')
    return '\n'.join(log),'\n'.join(s+['SF_END'])

class TestHistory(unittest.TestCase):
    def test_repeat_skip_pending(self):
        v,_=join(*rows())
        self.assertEqual([v[k] for k in ('matched','confirmed','worker_reported','repeated','unseen_pairs','missing_slots')],[3,2,4,1,1,1])
        self.assertEqual(v['latch_offset_ticks'],{0:3})
        self.assertEqual(v['pose_over_3_ticks'],0)
    def test_conflict(self):
        log,s=rows()
        with self.assertRaises(ValueError):join(log,s.replace(str(10*SCAN),str(10*SCAN+1)))
    def test_overrun(self):
        with self.assertRaises(ValueError):trace('entries-in-buffer/entries-written: 13/17')
    def test_coverage(self):
        log,s=rows()
        with self.assertRaises(ValueError):join(log,s+'\nSF_BEGIN\n1 2 1\nSF_END')
    def test_missing_id(self):
        log,s=rows()
        with self.assertRaises(ValueError):join(log.split('\n',1)[1],s)
    def test_duplicate(self):
        log,s=rows()
        with self.assertRaises(ValueError):join(log+'\n'+log,s)

if __name__=='__main__':unittest.main()
