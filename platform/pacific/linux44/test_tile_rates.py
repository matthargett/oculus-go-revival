# SPDX-License-Identifier: GPL-2.0-only
import unittest
from unittest.mock import patch
from tile_rates import rates, FIELDS, lease_status
from gpu_slots import BLOCKS

class Profile(unittest.TestCase):
    def setUp(self):
        self.record={'tile':[{'gmem_bytes':'1048576'}]}
        total=list(FIELDS)+['unused'+str(i) for i in range(32-len(FIELDS))]
        self.data={'app':'vulkan','events':{k:{'deltas':[42,1,8,3],'slot':0,'cp_results':[]} for k in total},'lockstep':[['gpr_read','gpr_write']],'opens':[],'stamp_ns':[i*1000000000 for i in range(5)],'stable_ticks':[2,3,4],'read_epochs':[0,1,1,1,1]}
        self.data['initial']={0:[0]}
        for v in self.data['events'].values():
            v.update(group=0,desired=0)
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

class Lease(unittest.TestCase):
    def setUp(self):
        self.home=dict(epochs=[2,3],selectors={'a':(0,1,2)})
        self.app=dict(app='vulkan',sample_ns=(50,70),reserved_before=32,
                      live_assignments=0,selectors=self.home['selectors'],epochs=[4,4],
                      stable_ticks=[1])

    def test_expiry(self):
        acquired=[(40,'acquired')]
        self.assertEqual(lease_status(self.app,acquired,self.home),'held')
        for t in (47,50,60,70):
            self.assertEqual(lease_status(self.app,acquired+[(t,'released')],self.home),
                             'no-continuous-lease')
        self.assertEqual(lease_status(self.app,acquired+[(71,'released')],self.home),'held')
        self.assertEqual(lease_status(self.app,[],self.home),'no-continuous-lease')

    def test_provenance(self):
        leases=[(40,'acquired')]
        self.assertEqual(lease_status(self.app,leases,None),'missing-home')
        for key,value in [('reserved_before',31),('live_assignments',1),
                          ('epochs',[3,3]),('epochs',[None,4]),('selectors',{}),
                          ('stable_ticks',[])]:
            self.assertNotEqual(lease_status(dict(self.app,**{key:value}),leases,self.home),'held')


if __name__=='__main__':unittest.main()
