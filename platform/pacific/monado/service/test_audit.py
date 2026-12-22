# SPDX-License-Identifier: MIT
import unittest

from audit import audit, feedback, history, SLOP
from test_timing import event, row


def panel(w):
    return f'{w.desired-SLOP} {w.present} {w.acquire}\n'


def block(*frames):
    return 'SURFACE 1 SurfaceView[Monado](BLAST)#16\n13888888\n' + ''.join(map(panel, frames))


class AuditTest(unittest.TestCase):
    def test_overlapping_polls_skip_and_reuse(self):
        a, b, c, d = [event(n, 3 if n < 4 else 5) for n in range(1, 5)]
        log = ''.join(map(row, (a, b, c, d)))
        values = block(a, c) + block(a, c, d)
        result, = audit(log, values, trim_ms=0, bins=True)
        self.assertEqual(result['paired'], 2)
        self.assertEqual(result['missing_scans'], 1)
        self.assertEqual(result['unpresented_warps'], 1)
        self.assertEqual(result['skipped_render_slots'], 0)
        self.assertEqual(result['changes'], 1)
        self.assertEqual(result['tracked_rewarps'], 1)
        self.assertEqual(result['phase_ms'], {3: [3, 1]})
        self.assertEqual(result['native_exact'], 3)

    def test_no_poll_or_log_gap_bridging(self):
        a, b, c = [event(n, 3) for n in (1, 2, 3)]
        log = row(a) + row(b) + row(c)
        self.assertEqual(list(audit(log, block(a)+block(b), trim_ms=0)), [])
        self.assertEqual(list(audit(row(a)+row(c), block(a, c), trim_ms=0)), [])
        self.assertEqual(history(block(a)+'0 0 0\n'+panel(b)), [])
        self.assertEqual(history(block(a, b).replace('SurfaceView', 'Background for SurfaceView')), [])
        with self.assertRaises(ValueError):
            history(block(c, b))

    def test_exclude_late_invalid_teardown(self):
        a, b, c = [event(n, 3) for n in (1, 2, 3)]
        log = row(a) + row(b) + row(c)
        panel = block(a, b, c._replace(present=b.present, acquire=b.acquire))
        with self.assertRaises(ValueError):
            list(audit(log, panel, trim_ms=0))
        result, = audit(log, panel, trim_ms=0, end_ns=b.pose)
        self.assertEqual(result['paired'], 1)

    def test_swapchain_metadata_is_separate(self):
        log = 'PacificM C 8 9 960 1080 2 1 1 1 35907 4 3\nPacificM C 9 8 0 13888889 0 0'
        clocks, _ = feedback(log)
        self.assertEqual(list(clocks), [9])
        with self.assertRaises(ValueError):
            feedback(log + ' 7')

    def test_feedback_is_cross_checked(self):
        a, b = [event(n, 3, 4) for n in (1, 2)]
        log = row(a) + row(b._replace(present=b.present+1))
        log += f'PacificM C {a.desired} {a.pose} 0 13888889 0 0\n'
        log += f'PacificM G {a.desired-SLOP} {a.present}\n'
        log += f'PacificM G {b.desired-SLOP} {b.present-1}\n'
        out, = audit(log, block(a, b), trim_ms=0)
        self.assertEqual(out['clocks'], {0: 1})
        self.assertEqual(out['wsi_exact'], 1)
        self.assertEqual(out['wsi_conflicts'], 1)
        self.assertEqual(out['native_conflicts'], 1)


if __name__ == '__main__':
    unittest.main()
