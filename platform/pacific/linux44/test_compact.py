# SPDX-License-Identifier: GPL-2.0-only
from pathlib import Path
import tempfile
import subprocess
import unittest


def compact(source,count=4096):
    return subprocess.run([binary,str(count)],input=source,capture_output=True,text=True,check=True).stdout


class TestCompact(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        global binary
        cls.tmp=tempfile.TemporaryDirectory()
        binary=Path(cls.tmp.name)/'test'
        subprocess.run(['cc','-std=gnu11','-Wall','-Wextra','-Werror','-DTEST_PACIFIC_SF_KGSL=1',
                        Path(__file__).with_name('test-compact.c'),'-o',binary],check=True)

    @classmethod
    def tearDownClass(cls):
        cls.tmp.cleanup()

    sample="""   sensitive-app-name-5712  [002] ...2   172.949224: adreno_cmdbatch_queued: ctx=21 ctx_prio=8 ts=712 queued=1 flags=CTX_SWITCH
   sensitive-app-name-5712  [002] ...1   172.949385: adreno_cmdbatch_submitted: ctx=21 ctx_prio=8 ts=712 inflight=2 flags=CTX_SWITCH ticks=121110708 time=172.935 rb_id=2 r/w=111/132, q_inflight=2
  worker-thread-252 [002] ...1   172.949527: adreno_cmdbatch_retired: ctx=21 ctx_prio=8 ts=712 inflight=2 recovery=none flags=CTX_SWITCH start=121112499 retire=121114036 rb_id=2, r/w=111/132, q_inflight=2
  untrusted-783 [000] ...2 172.950001: sched_wakeup: comm=sensitive pid=1393 prio=115 target_cpu=001
  untrusted-783 [001] ...1 172.951001: sched_switch: prev_comm=other prev_pid=783 prev_prio=122 prev_state=S ==> next_comm=secret next_pid=1393 next_prio=115
  other-113 [001] ...2 172.956020: syncpoint_fence_expire: ctx=22 fence=secret
   cfinteractive-370   [001] ...1   172.960952: cpu_frequency: state=979200 cpu_id=1
"""
    expected="""KQ 172.949224 21 712 8 5712 1
KS 172.949385 21 712 8 121110708 172000935 2 2
KR 172.949527 21 712 8 121112499 121114036 2 0
SL 172.950001 0 W - 115 -1
SL 172.951001 1 I - 115 122
172.960952: cpu_frequency: state=979200 cpu_id=1
"""

    def test_numbers_only(self):
        for n in (1, 7, 137, 199, 4096):
            self.assertEqual(compact(self.sample,n),self.expected)

    def test_reject_malformed(self):
        for text in (self.sample.replace('ticks=','oops='),self.sample[:-1],self.sample.replace('time=172.935','time=172.1000000')):
            with self.assertRaises(subprocess.CalledProcessError):
                compact(text)
        self.assertEqual(compact('CPU0: [LOST 21 EVENTS]\n'),'trace=lost\n')
