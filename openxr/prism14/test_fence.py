# SPDX-License-Identifier: GPL-3.0-only
import unittest
from fence import (analyze, batch_index, due, exact, measured, sources, ticket_summary,
                   tickets, ticks, windows, worker)
from history import Frame, SCAN

M = 1000000
D = 10*SCAN
A = Frame(1,1,D-25*M,D-SCAN,D-13*M,D-12*M,0,0,0,D-12*M,D-10*M,D+2*M,0,0,0,D+8*M,0,0)
B = Frame(2,2,D+4*M,D+4*M,D+5*M,D+7*M,0,0,0,D+6*M,D+24*M,D+30*M,0,0,0,D+36*M,0,0)
PROD = dict(task='Thread-2',queued=D+3*M,submitted=D+3*M,retired=D+21*M,
            ticks=0,start=0,retire=345600)
WARP = dict(task='PrismWarp',queued=D+5*M+100000,submitted=D+6*M,retired=D+23700000,
            ticks=57600,start=345619,retire=384019)
BATCHES = {(7,9):PROD,(7,10):WARP}
TICKET = (f'PacificXR XR_TICKET pair=2 enter={D+800000} locked={D+900000} due={D} '
          f'out={D+2800000} eye={D+2900000} timeout=1 waited=1')
LAYER = 'org.gorevival.xr14.vulkan/org.gorevival.xr14.PrismSurface#2'


def sample():
    log = f'PacificXR XR_GRID scan_ns={SCAN} app_offset_us=700\n'
    log += 'PacificXR XR_PANEL aligned=1 expected_ns=0 phase_ns=0 lead_ns=3500000\n'+TICKET+'\n'
    log += ''.join('PacificXR XR_HISTORY row '+' '.join(map(str,f))+'\n' for f in [A,B])
    timeline = f'LAYER={LAYER}\nSF_BEGIN\n1 {A.present} {A.ready}\n2 {B.present} {B.ready}\nSF_END'
    lines = []
    def add(task,t,event,msg):
        lines.append((t,f'{task} [001] ...1 0.{t:09d}: {event}: {msg}'))
    for i,x in enumerate([1,15,29]):
        add('surfaceflinger-10',D+x*M,'tracing_mark_write',f'B|10|commit {i}')
        add('surfaceflinger-10',D+x*M+500000,'tracing_mark_write','B|10|latchBuffers')
    for f in [A,B]:
        add('surfaceflinger-10',f.latch+50000,'tracing_mark_write',f'I|10|latchBuffer {LAYER} - {f.id}')
    for (ctx,seq),b in BATCHES.items():
        for stage in ('queued','submitted','retired'):
            fields = ' '.join(f'{k}={b[k]}' for k in ('ticks','start','retire'))
            add(f'{b["task"]}-{seq}',b[stage],'adreno_cmdbatch_'+stage,f'ctx={ctx} ts={seq} {fields}')
    return log,timeline,'\n'.join(s for _,s in sorted(lines))


class FenceTest(unittest.TestCase):
    def test_exact_join(self):
        data = analyze(*sample(),True)
        self.assertEqual(data['counts']['missing_slots'],1)
        gap, = data['gaps']
        self.assertEqual(gap['group'],'pending')
        for flag in ('same_app_slot','ticket','timeout','contiguous','sampled_producer',
                     'pending_at_latch_group','due_matches'):
            self.assertTrue(gap['flags'][flag])
        self.assertEqual(gap['ms']['warp_wait'],15.001)
        self.assertEqual(gap['ms']['producer_overlap'],15)
        self.assertEqual(gap['ms']['ready_minus_latch_group'],8.5)
        self.assertEqual(data['tickets']['counts']['timeout_producer_first_pending'],1)

    def test_no_synthetic_timeout(self):
        log,layer,trace = sample()
        data = analyze(log.replace(TICKET,''),layer,trace,True)
        self.assertNotIn('timeout',data['gaps'][0]['flags'])
        self.assertIsNone(data['tickets'])

    def test_timeouts_are_not_order(self):
        key = (7,8)
        r = ticket_summary(tickets(TICKET),[A,B],0,{}, {(7,9):2},{2:key},
                           {key:dict(queued=D+1000000),(7,9):PROD},{2:'normal'})
        self.assertEqual(r['counts']['timeout_worker_first_normal'],1)

    def test_clip_unknown_batch(self):
        for before in ({(8,9):PROD},{(7,8):PROD},{(7,9):dict(PROD,start=999999999)}):
            flags,_ = worker(B,A,D,0,(7,10),before | {(7,10):WARP},{},{},D+15*M)
            self.assertNotIn('after_producer',flags)
        self.assertEqual(ticks(19199,0xffffffff),1000000)
        self.assertIsNone(measured(dict(WARP,submitted=D)))

    def test_ambiguity(self):
        with self.assertRaises(ValueError):
            batch_index([A,B],{(7,10):WARP,(7,11):WARP})
        with self.assertRaises(ValueError):
            exact([A,B._replace(ready=A.ready)],[],[],{},[])
        with self.assertRaises(ValueError):
            exact([A,B],[(A.present,0,A.ready)],[A.latch+M],{1:(0,A.latch)},[])
        layer = [(A.present,0,A.ready),(D+22*M,0,55),(B.present,0,B.ready)]
        rows = exact([A,B],layer,[A.latch-M,B.latch-M],{1:(0,A.latch),2:(1,B.latch)},[])
        self.assertIsNone(rows[1])
        self.assertFalse(any(a and b for a,b in zip(rows,rows[1:])))

    def test_publication(self):
        self.assertEqual(sources([A,B],BATCHES,{7},tickets(TICKET)),{(7,9):2})
        self.assertEqual(sources([A,B],{(7,9):PROD,(7,8):PROD},{7},tickets(TICKET)),{})
        self.assertEqual(sources([B],BATCHES,{7},tickets(TICKET)),{})
        with self.assertRaises(ValueError):
            sources([A,B],{(7,9):dict(PROD,queued=D+M)},{7},tickets(TICKET))

    def test_ticket_validation(self):
        for line in (TICKET+'\n'+TICKET,TICKET.replace('waited=1','waited=0'),TICKET+'x'):
            with self.assertRaises(ValueError):
                tickets(line)

    def test_window_end_and_grid(self):
        self.assertEqual(due(A,0,False),D)
        self.assertEqual(due(A,0,True),D+SCAN)
        self.assertIsNone(due(A._replace(sample=D-2*M,swap=D-M),0,False))
        data = windows('PacificXR XR_HISTORY row 12\nPacificXR XR_HANDOFF wait=1 timeout=1\n'
                       'PacificXR XR_WARP api=VK posts=18 busy=0')
        self.assertEqual(data[18]['timeout'],1)
        self.assertNotIn(19,data)


if __name__ == '__main__':
    unittest.main()
