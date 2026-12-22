# SPDX-License-Identifier: GPL-3.0-only
import unittest
from fence import presentations,present_times,tickets,due,analyze,ticket_summary
from test_fence import D,M,A,B,WARP,PROD,TICKET,BATCHES,sample

A1 = A._replace(begin=D-20*M)
P = (f'PacificXR XR_PRESENT pair=1 begin={A1.begin} dequeued={A1.begin+M} '
     f'sample={A1.sample} submit={A1.sample+120000} enter={A1.sample+250000} '
     f'returned={A1.swap-10000} out={A1.swap}')


class TestPresent(unittest.TestCase):
    def test_matching(self):
        seen,stats=presentations(P,[A1,B])
        self.assertEqual(stats['joined'],1)
        self.assertEqual(stats['unlogged'],0)
        self.assertEqual(sum(present_times(seen[1]).values()),A1.swap-A1.begin)
        self.assertEqual(present_times(seen[1])['present_call'],740000)
        self.assertEqual(due(A1,0,False,seen[1]),D)
        log,timeline,trace=sample()
        log=log.replace(str(A.begin),str(A1.begin))+'\n'+P
        g=analyze(log,timeline,trace,True)['gaps'][0]
        self.assertEqual(g['ms']['prior1_present_call'],.74)

    def test_missing_submit(self):
        line=P.replace(f'submit={A1.sample+120000}','submit=0')
        seen,stats=presentations(line,[A1,B])
        self.assertEqual(stats['missing_submit'],1)
        phases=present_times(seen[1])
        self.assertEqual(set(phases),{'dequeue','lock_to_pose','present_call','after_present'})
        self.assertEqual(phases['present_call'],740000)
        with self.assertRaises(ValueError):
            presentations(line.replace('submit=0','submit=1'),[A1,B])

    def test_invalid(self):
        for text in (P+'\n'+P,P.replace('pair=1','pair=2'),P.replace('submit=','sub=')):
            with self.assertRaises(ValueError):
                presentations(text,[A1,B])
        self.assertEqual(presentations(P,[A1,B._replace(swap=B.swap+4*M)])[1]['unlogged'],1)

    def test_long_gate(self):
        line=TICKET.replace(f'due={D}','due=0')
        with self.assertRaises(ValueError):
            tickets(line)
        data=tickets(line.replace(f'enter={D+800000}',f'enter={D-6*M}'))
        self.assertEqual(ticket_summary(data,[A1,B],0,{}, {},{},BATCHES,{})['counts']['no_due'],1)

    def test_early(self):
        line=TICKET.replace(f'enter={D+800000}',f'enter={D-3*M}').replace(f'locked={D+900000}',f'locked={D-2*M}')
        data=tickets(line)
        b=ticket_summary(data,[A1,B],0,{}, {(7,9):2},{2:(7,10)},BATCHES,{2:'pending'})
        self.assertEqual(b['counts']['early_timeout_producer_first_pending'],1)
