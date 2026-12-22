# SPDX-License-Identifier: GPL-2.0-only
from pathlib import Path
from readback import report
import os
import unittest


@unittest.skipUnless('WAKE_IDLE_FIXTURE' in os.environ, 'run test.sh to generate the C fixture')
class TestReport(unittest.TestCase):
    def test_real_log(self):
        log = Path(os.environ["WAKE_IDLE_FIXTURE"]).read_text().split('wake-idle arm ')[1:]
        self.assertEqual(report('wake-idle arm '+log[0])['mode'],2)
        on = 'wake-idle arm '+log[1]
        tasks = report(on)['tasks']
        self.assertEqual(tasks['XR']['restoration'],'ok')
        self.assertEqual(tasks['GPU']['restoration'],'preserved')
        self.assertEqual(tasks['renderer']['start_ms'],1000)
        self.assertEqual(tasks['renderer']['last_ms'],4100)
        with self.assertRaises(ValueError):
            report(on.split('wake-idle restore')[0])
        with self.assertRaises(ValueError):
            report(on.replace('actual=1','actual=0'))
        with self.assertRaises(ValueError):
            report('wake-idle arm '+log[2])
        with self.assertRaises(ValueError):
            report(on+on)


if __name__=='__main__':
    unittest.main()
