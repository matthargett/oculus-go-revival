# SPDX-License-Identifier: GPL-2.0-only
from copy import deepcopy
from pathlib import Path
from hashlib import sha256
from tempfile import TemporaryDirectory
from unittest import TestCase,main
from unittest.mock import patch

from gpu_slots import observations,summarize
from lineage_lab import DISPLAY_AUDITS
from test_display_profile import guest

def fixture():
    record = {'begin':[dict(app='gles', ns='1500000000',seconds='2')],
              'slot':[dict(group='7', key='ras_test', id='4', lo='1030', hi='1031')],
              'absolute':[], 'inventory':[]}
    for step in ['before','assigned','sampled']:
        record['inventory'].append(dict(when=step, group='7',size='4',errno='0',
            slot0='4294967295',slot1='4294967295',slot2='4294967295',
            slot3='4294967295' if step=='before' else '4'))
    log = '[ 1.800000] pacific-pc cp=1 epoch=1 pid=111 group=7 slot=3 id=4 rc=0\n'
    for i in range(3):
        record['absolute'].append(dict(tick=str(i),ns=str((i+2)*10**9),ok='1',ras_test=str(3+i)))
        log += f'[ {2+i}.000310] pacific-pc read={i+1} epoch=1 pid=111 count=1\n'
    return record,log

class Slots(TestCase):
    def test_confirmed(self):
        rec,log=fixture()
        events=observations(log+log)
        self.assertEqual(len(events),4)
        out=summarize(rec,events)
        self.assertEqual(out['stable_ticks'],[1,2])
        self.assertEqual(out['events']['ras_test']['cp_results'],[0])
        self.assertEqual(out['initial'][7],[None]*4)
    def test_unverified_and_lost(self):
        rec,log=fixture()
        self.assertFalse(summarize(rec,[])['stable_ticks'])
        out=summarize(rec,[e for e in observations(log) if e['ns']!=3000310000])
        self.assertFalse(out['stable_ticks'])
    def test_wait_and_rollback(self):
        rec,log=fixture()
        events=observations(log.replace('rc=0','rc=-11'))
        out=summarize(rec,events)['events']['ras_test']
        self.assertEqual(out['cp_results'],[-11])
        self.assertFalse(out['rollbacks'])
    def test_restarts_and_regression(self):
        rec,log=fixture()
        events=observations(log.replace('read=3 epoch=1','read=3 epoch=2'))
        out=summarize(rec,events)
        self.assertEqual(out['stable_ticks'],[1])
        self.assertEqual(out['restart_ticks'],[2])
        rec['absolute'][1]['ras_test']='1'
        out=summarize(rec,events)['events']['ras_test']
        self.assertEqual(out['rollbacks'],[1])
    def test_wrong_or_duplicate_offsets(self):
        rec,log=fixture()
        for edit in [dict(lo='1029'),dict(hi='1030')]:
            bad=deepcopy(rec)
            bad['slot'][0].update(edit)
            with self.assertRaisesRegex(ValueError,'MMIO'):
                summarize(bad,observations(log))
        rec['slot']*=2
        with self.assertRaisesRegex(ValueError,'reused'):
            summarize(rec,observations(log))
    def test_changed_and_truncated(self):
        rec,log=fixture()
        rec['inventory'][-1]['slot3']='0'
        with self.assertRaisesRegex(ValueError,'reservation'):
            summarize(rec,observations(log))
        with self.assertRaisesRegex(ValueError,'invalid sample size'):
            observations(log.replace('count=1','count='))
        with self.assertRaisesRegex(ValueError,'conflicting'):
            observations(log+log.replace('rc=0','rc=1'))
    def test_digest_on_equal_size(self):
        payloads=[b'a', b'b']
        with TemporaryDirectory() as folder,patch.dict(DISPLAY_AUDITS,
                {1:tuple(sha256(p).hexdigest() for p in payloads)},clear=True):
            path=Path(folder).resolve()/'helper'
            for p in payloads:
                path.write_bytes(p)
                self.assertEqual(guest(path),p)
            path.write_bytes(b'c')
            with self.assertRaisesRegex(ValueError,'digest'):
                guest(path)

if __name__=='__main__':
    main()
