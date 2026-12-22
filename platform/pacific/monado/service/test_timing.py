# SPDX-License-Identifier: MIT
import unittest

import timing


def event(num, source, mode=2):
    pose = 1000000000 + num * timing.SCAN
    t = pose + 3000000
    fields = timing.W(mode, num, num+2, 1, source, 1, 1, 1, 1,
                      pose, t, t, t-900, t-400, t-300, 100, 0, t, t+100, t+200, t+300)
    return fields


def row(w):
    return 'PacificM W ' + ' '.join(map(str, w)) + '\n'


def sf(w, name='SurfaceView[Monado](BLAST)#9'):
    return f'SURFACE 1 {name}\n{timing.SCAN}\n{w.target} {w.present} {w.acquire}\n'


class TimingTest(unittest.TestCase):
    def test_reuse_gaps_and_gate(self):
        w = event(1, 3)
        late = event(3, 8)
        msgs = row(w) + row(event(2, 3)) + row(late._replace(present=late.present + timing.SCAN)) + row(event(6, 9))
        msgs += f'PacificM A 2 3 {w.pose} {w.pose+110000} 300\n'
        msgs += f'PacificM F 2 3 300 {w.pose} {w.pose+120000} {w.pose+150000}\n'
        r, = timing.report(msgs)
        self.assertEqual(r['tracked_rewarps'], 1)
        self.assertEqual(r['missing_scans'], 1)
        self.assertEqual(r['system_gaps'], 2)
        self.assertEqual(r['paired_intervals'], 2)
        self.assertEqual(r['prediction_stalls'], 1)
        self.assertEqual(r['app_fence_waits'], 1)
        self.assertAlmostEqual(r['source_hz'] * 2, r['display_hz'], places=2)

    def test_sf_exact_matches(self):
        w = event(1, 3)
        msg = row(w._replace(present=0))
        other = w._replace(present=w.present+1)
        for bad in ('', sf(w, 'Background for SurfaceView[Monado](BLAST)#9'),
                    sf(w._replace(acquire=w.acquire+1)), sf(w)+sf(other)):
            r, = timing.report(msg, bad)
            self.assertEqual(r['presented'], 0)
        r, = timing.report(msg, sf(w)*2)
        self.assertEqual(r['sf_matches'], 1)
        with self.assertRaises(ValueError):
            list(timing.report(row(w), sf(other)))

    def test_expired_history(self):
        w = event(1, 3)
        msg = row(w._replace(present=0, status=-2, acquire=0))
        for slop in [500000, 499999]:
            r, = timing.report(msg, sf(w._replace(target=w.desired-slop)))
            self.assertEqual(r['sf_via_desired'], int(slop == 500000))
            self.assertEqual(r['presented'], int(slop == 500000))

    def test_pacing(self):
        w = event(1, 4, 3)
        n = w.pose
        msg = f'PacificM T {n} 2000000\n'
        times = [n+1000000*i for i in range(7)]
        msg += 'PacificM P 1 ' + ' '.join(map(str, times)) + '\n'
        msg += row(w) + row(event(2, 5, 3))
        r, = timing.report(msg, sf(w), sf_only=True)
        self.assertEqual(r['corrected'], 1)
        self.assertEqual(r['presented'], 1)
        self.assertEqual(r['app_work'], 1)
        self.assertEqual(r['timing_ms']['planned_sleep'], [1, 1, 1])
        self.assertEqual(r['timing_ms']['corrected_error'], [-2, -2, -2])
        with self.assertRaises(ValueError):
            list(timing.report(msg + f'PacificM T {n} 2000000\n'))

    def test_mixed_sessions(self):
        w = event(1, 3)
        line = row(w)
        r = list(timing.report(line+'PacificM window present=1\n'+line+row(event(2, 2, 1))))
        self.assertEqual([s['mode'] for s in r], [2, 2, 1])
        with self.assertRaises(ValueError):
            list(timing.report(line*2))


if __name__ == '__main__':
    unittest.main()
