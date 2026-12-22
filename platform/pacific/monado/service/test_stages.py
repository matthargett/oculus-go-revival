# SPDX-License-Identifier: MIT
import unittest
from stages import report
from test_deadline import cycle, history


def frame(n, dropped=False, inject=0):
    pose = 120150000+n*13900000
    wall = [100000+inject]*7+[350000]+[100000,200000,700000]
    samples = ' '.join(f'{t} 50000' for t in wall)
    return cycle(n, dropped=dropped) + f'PacificM Z {n} {pose} 1 3 1 2 3 0 {samples}\n'


class TestStages(unittest.TestCase):
    def test_gap(self):
        d = report(frame(1)+frame(2, True)+frame(3), history(1,3))
        self.assertEqual(d['missing_scans'], 1)
        self.assertEqual(d['dropped']['minor_faults'], 3)
        self.assertEqual(d['dropped']['pose_to_submit_ms'], [1.05]*4)
        self.assertEqual(d['displayed']['phases_ms']['hint']['cpu'], [.05]*4)
        self.assertEqual(d['first_delayed']['count'], 1)
        self.assertEqual(d['displayed']['count'], 2)
        self.assertEqual(len(d['details']), 1)
        self.assertTrue(d['details'][0]['dropped'])

    def test_late_display_then_skip_successor(self):
        log = (frame(1)+frame(2)+frame(3, True)+frame(4)).replace('169500000', '183400000')
        sf = history(1,2,4).replace('169500000', '183400000')
        d = report(log, sf)
        self.assertEqual(d['missing_scans'], 1)
        self.assertEqual(d['dropped']['count'], 1)
        self.assertEqual([(x['system'], x['dropped'], x['follows_gap_start']) for x in d['details']],
                         [(2, False, True), (3, True, False)])

    def test_mismatch(self):
        for log in (cycle(1), frame(1, inject=1),
                    frame(1).replace('Z 1', 'Z 2'),
                    frame(1) + 'PacificM Z 1\n',
                    frame(1)+frame(1).splitlines()[-1]+'\n'):
            with self.assertRaises(ValueError):
                report(log+frame(2), history(1, 2))

    def test_missing_ordinary_display_only(self):
        d = report(frame(1)+cycle(2)+frame(3),history(1,2,3),allow_missing_shown=True)
        self.assertEqual(d['missing_shown_stages'],[2])
        self.assertEqual((d['covered'],d['displayed']['count']), (3,2))
        for log in (frame(1)+cycle(2, dropped=True)+frame(3),
                    cycle(1)+frame(2,True)+frame(3),
                    frame(1)+frame(2,True)+cycle(3)):
            with self.assertRaises(ValueError):
                report(log,history(1,3),allow_missing_shown=True)

    def test_missing_pair_is_unknown(self):
        d = report(frame(1)+frame(3)+frame(4), history(1,3,4))
        self.assertEqual((d['missing_scans'], d['measured'], d['covered']), (0,3,2))
        with self.assertRaises(ValueError):
            report(frame(1)+frame(2), history(1)+history(2))

    def test_frequency_changes(self):
        text = frame(1)+frame(2)+frame(3)
        pulse = ('worker [000] 0.130000: cpu_frequency: state=307200 cpu_id=0\n'
                 'worker [001] 0.134500: cpu_frequency: state=1593600 cpu_id=1\n')
        stable = text.replace('1 3 1 2 3 0 ', '1 0 1 2 3 0 ')
        r = report(stable, history(1,2,3), pulse=pulse)
        self.assertEqual(r['frequency_bins']['transition']['frames'], 1)
        self.assertEqual(r['frequency_bins']['policy0_1593600kHz']['frames'], 2)
        r = report(text, history(1,2,3), pulse=pulse)
        self.assertEqual(r['frequency_bins']['migrated']['frames'], 3)
        with self.assertRaises(ValueError):
            report(text, history(1,2,3), pulse=pulse+'CPU: 1 [LOST 2 EVENTS]')
