# SPDX-License-Identifier: MIT
import unittest
from producer import report
from test_flight import trial, job


def guarded():
    log,sf,pulse=trial()
    log=log.replace('window=100000000,200000000','window=100000000,200000000 intervals=1')
    log+='DirectAHB guard considered=1 deferred=1 errors=0\n'
    log+='DirectAHB deferred=154400000,13903800,147000000,148600000,148800000,149500000\n'
    # The warp KQ at 149150 us precedes the held app batch here.
    pulse=pulse.replace(job(2,21,111,148150,500,60000,780800,8),
                        job(2,21,111,149250,500,60000,801920,8))
    return log,sf,pulse


class Producer(unittest.TestCase):
    def test_collision(self):
        log,sf,pulse=trial()
        log+='PacificM P 1 142000000 143000000 143100000 144000000 151000000 153000000 155000000\n'
        d=report(log,sf,pulse)
        self.assertEqual(d['collision_batches'],1)
        self.assertEqual(d['collisions'][0]['display_lead_ns'],6850000)
        self.assertEqual(d['cohorts']['collided']['count'],1)
        self.assertEqual(d['sensitivity'][0]['collisions'],1)

    def test_queue_order(self):
        log,sf,pulse=guarded()
        d=report(log,sf,pulse,True)['guard']
        self.assertEqual(d['warp_queued_before_client'],1)
        self.assertEqual(d['warp_submitted_first'],1)
        self.assertEqual(d['requested_ms'],[1.6]*4)
        self.assertEqual(d['elapsed_ms'],[1.8]*4)
        for old,new in [('errors=0','errors=1'),('deferred=1 errors','deferred=2 errors'),
                        ('148800000','148000000'),('149500000','149200000')]:
            with self.assertRaises(ValueError):
                report(log.replace(old,new),sf,pulse,True)
        with self.assertRaises(ValueError):
            report(log,sf,pulse)

    def test_missing_logs(self):
        log,sf,pulse=guarded()
        log=log.replace('considered=1 deferred=1','considered=2 deferred=2').replace('intervals=1','intervals=2')
        with self.assertRaises(ValueError):
            report(log,sf,pulse,True)
        guarded_data=report(log,sf,pulse,True,True)['guard']
        self.assertEqual(guarded_data['retained'],1)
        self.assertEqual(guarded_data['deferred'],2)
        self.assertEqual(guarded_data['submitted_first_bounds'],[1,2])
        for old,new in [('149500000','149200000'),('errors=0','errors=1'),('deferred=2 errors','deferred=0 errors')]:
            with self.assertRaises(ValueError):
                report(log.replace(old,new),sf,pulse,True,True)
