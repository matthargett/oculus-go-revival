#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
from verify import verify
import contextlib
import io
import unittest

def fixture():
    rows = ['Starting: Intent { act=android.intent.action.MAIN cat=[android.intent.category.LAUNCHER] }',
            'Status: ok', 'Activity: org.gorevival.cinema14/.Cinema',
            'movie source=REMOTE_SUBMIX rate=48000 channels=2 frames=576000 startNs=1000000000 '
            'elapsedMs=12000 maxPollUs=3030 nonzeroL=251240 nonzeroR=282234 different=212045']
    for i in range(12):
        ref = 24000*i + 480
        read = 3100000000 + round(ref*1e9/48000)
        rows.append(f'movie marker={i} ref={ref} frame={ref+100000} offset=100000 readNs={read} '
                    'left=0.99991 right=0.99003 crossed=0.76543/0.72410')
    rows.extend(['movie matches=12 total=12 slips=0 maxSlipFrames=0',
                 'PASS software Cinema stereo submix', 'finished exit=0 signal=0'])
    return '\n'.join(rows)

LOG = ('PacificCinema stream ready_ms=1000.0 prime_frames=3072 \nother output\n'
       'PacificCinema movie first_submit open_ns=2000000000 input_us=345687 frame=0 pts_us=0 '
       'output_us=999990 release_us=1000100 target_us=1000090 \n')

class Test(unittest.TestCase):
    def test_times(self):
        output = io.StringIO()
        with contextlib.redirect_stdout(output):
            self.assertEqual(verify(fixture(), LOG), 0)
        self.assertIn('p50 99.899 to 100.010 ms', output.getvalue())
        self.assertIn('p95 99.899 to 100.010 ms', output.getvalue())

    def test_bad(self):
        for a, b in [('marker=3', 'marker=1'), ('left=0.99991', 'left=0.80001'),
                     ('crossed=0.76543', 'crossed=0.99000'),
                     ('exit=0', 'exit=1'), ('frames=576000', 'frames=588880'),
                     ('REMOTE_SUBMIX', 'OTHER'), ('different=212045', 'different=0'),
                     ('offset=100000', 'offset=-1'), ('maxSlipFrames=0', 'maxSlipFrames=1'),
                     ('Activity: org.', 'Activity: com.')]:
            with self.subTest(a=a), self.assertRaises(ValueError):
                verify(fixture().replace(a, b, 1))

if __name__ == '__main__':
    unittest.main()
