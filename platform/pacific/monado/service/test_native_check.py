# SPDX-License-Identifier: MIT
import unittest

from audit import SLOP
from native_check import check
from timing import W, SCAN


def warp(i, **changes):
    t = 100000000 + i*SCAN
    row = W(6, i, i, 1, t-8000000, 1, 1, 1, 1, t, t+7000000, t+3000000,
            t+4000000, t+4800000, t+6000000, 1000000, 0, t+5500000, t+9000000,
            t+10000000, t+21500000)
    return row._replace(**changes)


def recording(*rows):
    return 'PacificM window present=1\n'+''.join('PacificM W '+' '.join(map(str,w))+'\n' for w in rows)


def history(rows, fallback=None):
    lines = ['SURFACE 1 SurfaceView[Monado](BLAST)#77']
    for w in rows:
        d = w.desired-SLOP
        lines.append(f'{d} {w.present} {d if w.system==fallback else w.acquire}')
    return '\n'.join(lines)


class NativeCheck(unittest.TestCase):
    def setUp(self):
        self.rows = [warp(i) for i in range(1, 6)]
        self.args = dict(window=1, start_ns=warp(1).pose, end_ns=warp(5).pose)

    def test_gap_and_tail(self):
        self.rows[3] = warp(4, latch=-2, first=-2, present=-2)
        data = check(recording(*self.rows), surface=history(self.rows[:3]), **self.args)
        self.assertEqual((data['rows'],data['paired'],data['sf_pairs']), (5,3,2))
        self.assertEqual((data['missing_scans'],data['unpresented_warps']), (1,1))
        self.assertEqual(data['native_only_gaps'], [(3,5,1)])
        self.assertEqual(data['missing_wsi'], [1,2,3,5])

    def test_duration_and_session(self):
        rows = [warp(i) for i in range(1, 90)]
        rows[-1] = rows[-1]._replace(source=rows[-2].source)
        log = recording(*self.rows)+recording(*rows)
        d = check(log, 2, seconds=1)
        self.assertEqual(d['end_ns'], rows[-2].pose)
        self.assertEqual(d['start_ns'], rows[-2].pose-10**9)
        for options in (dict(window=3, seconds=1),dict(window=1, seconds=1),
                        dict(window=2, seconds=0),dict(window=2, start_ns=1),
                        dict(window=2, seconds=1, end_ns=100)):
            with self.assertRaises(ValueError):
                check(log, **options)

    def test_bracket_missing(self):
        for deleted in (0,1,2,3,4):
            log = recording(*(w for i,w in enumerate(self.rows) if i!=deleted))
            with self.assertRaises(ValueError):
                check(log, **self.args)
        for cut in (warp(2).pose-1, warp(2).pose+1):
            with self.assertRaises(ValueError):
                check(recording(warp(1),warp(3),warp(4),warp(5)), 1, cut, warp(5).pose)

    def test_bad_fences(self):
        invalid = (dict(status=1),dict(ok=0),dict(warp=0),dict(layers=0),
                   dict(acquire=warp(3).submit-1),dict(first=-2),
                   dict(present=-1),dict(present=2**63-1),dict(present=warp(2).present),
                   dict(latch=-2, first=-2, present=0),dict(number=warp(2).number),
                   dict(desired=warp(2).desired))
        for kwargs in invalid:
            self.rows[2] = warp(3,**kwargs)
            with self.subTest(kwargs=kwargs), self.assertRaises(ValueError):
                check(recording(*self.rows), **self.args)
        for i in (0,-1):
            rows = [warp(k) for k in range(1,6)]
            rows[i] = rows[i]._replace(latch=-2, first=-2, present=-2)
            with self.assertRaises(ValueError):
                check(recording(*rows), **self.args)

    def test_wsi_conflict(self):
        log = recording(*self.rows)
        w = warp(2)
        good = f'PacificM G {w.desired-SLOP} {w.present}\n'
        self.assertEqual(check(log+good, **self.args)['wsi_exact'], 1)
        with self.assertRaises(ValueError):
            check(log+good+f'PacificM G {w.desired-SLOP} {w.present+1}\n', **self.args)
        self.rows[1] = warp(2, latch=-2, first=-2, present=-2)
        with self.assertRaises(ValueError):
            check(recording(*self.rows)+good, **self.args)

    def test_exclusion_does_not_change_native_count(self):
        log = recording(*self.rows)
        surface = history(self.rows, fallback=3)
        with self.assertRaises(ValueError):
            check(log, surface=surface, **self.args)
        d = check(log, surface=surface, exclude_system=3, **self.args)
        self.assertEqual((d['paired'], d['sf_pairs'],d['missing_scans']), (4,2,0))
        self.assertEqual(d['native_only_gaps'],[])
        with self.assertRaises(ValueError):
            check(log, surface=surface, exclude_system=2, **self.args)
        with self.assertRaises(ValueError):
            check(log, surface=history([warp(1),warp(3)]), **self.args)
