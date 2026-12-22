# SPDX-License-Identifier: MIT
import unittest
from flight import jobs, pick_warps, report, tick_ns, union
from test_stages import frame
from test_deadline import history


def job(i,ctx,tid,queued,ring,elapsed,reference,prio=4):
    ts=reference+ring
    submitted=queued+100
    local=submitted-10
    retired=local+round(tick_ns(ring+elapsed)/1000)+100
    return (f'KQ 0.{queued:06} {ctx} {i} {prio} {tid} 1\n'
            f'KS 0.{submitted:06} {ctx} {i} {prio} {reference} {local} 1 2\n'
            f'KR 0.{retired:06} {ctx} {i} {prio} {ts} {ts+elapsed} 1 0\n')


def trial():
    log='DirectAHB window=100000000,200000000\nDirectAHB active=2560x1440\n'
    pulse=''
    for i in (1,2,3):
        edge=127800+i*13900
        queued=edge-6600+150
        reference=400000*i
        log+=frame(i,i==2)
        pulse+=job(i,42,555,queued,52800 if i==2 else 3840,105600,reference)
        if i==2:
            log=log.replace('155100000 157400000','157700000 157400000')
            log+='PacificM R 88 111 I,146200000,146250000,1,2 R,151000000,151010000,5,6\n'
            pulse+=job(i,21,111,queued-1000,500,60000,reference-19200,8)
            pulse+=f'KQ 0.{queued:06} 42 0 4 555 1\n'
    return log,history(1,3),pulse


class KGSL(unittest.TestCase):
    def test_join(self):
        data=report(*trial())
        self.assertEqual((data['measured'],data['matched'],data['context'],data['issuer']), (3,3,42,555))
        self.assertEqual(data['excluded'], {'dependency_rows':1})
        self.assertEqual(data['uncovered_first'],[])
        event=data['events'][0]
        self.assertEqual(event['bucket'],'submit_acquire_minus_gpu')
        batch=event['batch']
        self.assertEqual(batch['terms_ns']['ring'],2750000)
        self.assertEqual(batch['terms_ns']['batch_minus_warp'],0)
        self.assertEqual(batch['producer_overlap_ns'],2151042)
        self.assertEqual(batch['other_contexts'],[21])
        self.assertEqual(batch['residual_ns'],3200000)

    def test_recycled_context(self):
        log,sf,pulse=trial()
        # Another activity reused this context after teardown with a different priority.
        extra=job(2,42,772,300000,500,900,900000,8)
        data=report(log,sf,pulse+extra)
        self.assertEqual(data['matched'],3)
        other=data['events'][0]['batch']['producer_batches']
        self.assertEqual((other[0]['priority'],other[0]['submitted_lead_ns']), (8,1000000))
        with self.assertRaises(ValueError):
            jobs(pulse+extra+extra)

    def test_ambiguity(self):
        log,sf,pulse=trial()
        for bad in ('trace=lost','trace=full','sf=malformed',pulse):
            with self.assertRaises(ValueError):
                report(log,sf,pulse+bad)
        with self.assertRaises(ValueError):
            report(log,sf,pulse.replace('555','111'))
        with self.assertRaises(ValueError):
            pick_warps({1:(10,20)},jobs(pulse)[0])
        self.assertEqual(union([(1,10),(5,15),(20,22)]),16)

    def test_uncertain_clocks(self):
        log,sf,pulse=trial()
        altered='\n'.join(line.replace('148240','148040')
                          if line.startswith('KS ') and ' 21 ' in line else line for line in pulse.splitlines())
        self.assertNotEqual(altered,pulse.rstrip())
        entry=report(log,sf,altered)['events'][0]['batch']
        self.assertEqual(entry['producer_overlap_ns'],0)
        self.assertEqual(entry['ambiguous_clock_pairs'],1)
