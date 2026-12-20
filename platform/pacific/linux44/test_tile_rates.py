# SPDX-License-Identifier: GPL-2.0-only
import unittest
from unittest.mock import patch
from tile_rates import rates, FIELDS
from gpu_slots import BLOCKS

class Profile(unittest.TestCase):
    def setUp(self):
        self.record={'tile':[{'gmem_bytes':'1048576'}]}
        total=list(FIELDS)+['unused'+str(i) for i in range(32-len(FIELDS))]
        self.data={'app':'vulkan','events':{k:{'deltas':[42,1,8,3],'slot':0,'cp_results':[]} for k in total},'lockstep':[['gpr_read','gpr_write']],'opens':[],'stamp_ns':[i*1000000000 for i in range(5)],'stable_ticks':[2,3,4],'read_epochs':[0,1,1,1,1]}
    def analyze(self):
        with patch('tile_rates.summarize',return_value=self.data):
            return rates(self.record,[])
    def test_mask(self):
        self.data['events']['rb_busy']['deltas'][2]=-1
        r=self.analyze()
        self.assertEqual(r['stable_ticks'],[2,4])
        self.assertEqual(r['events_per_s']['vsc_busy'],2)
        self.assertIsNone(r['events_per_s']['gpr_write'])
    def test_missing(self):
        self.data['events'].pop('vsc_busy')
        with self.assertRaisesRegex(ValueError,'incomplete'):self.analyze()
    def test_failed(self):
        self.data['events']['rb_busy']['cp_results']=[-1]
        with self.assertRaisesRegex(ValueError,'command error'):self.analyze()
    def test_unknown(self):
        self.data['stable_ticks']=[]
        self.assertIsNone(self.analyze()['events_per_s']['rb_color_write'])
    def test_blocks(self):
        self.assertEqual(BLOCKS[11],(0x440,8))
        self.assertEqual(BLOCKS[23],(0x450,2))
if __name__=='__main__':unittest.main()
