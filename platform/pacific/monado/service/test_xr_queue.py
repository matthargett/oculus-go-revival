# SPDX-License-Identifier: MIT
import unittest

from client import Call
from xr_queue import report, split


def data():
    rows, calls = [], []
    for n, start in enumerate((0, 8, 22, 31)):
        rows.append([n, rows[-1][5] if n else 0, start+2, start+3, start+3.5, start+4, start+6])
        for api, t in zip('WBAIVSLLPREP', (0,.1,.2,.3,.4,.5,1,1.9,2.5,4,5.9,6)):
            stamp = int((100+start+t)*1e6)
            calls.append(Call(api, stamp, stamp+100000, 0, 0))
    return rows, calls


class TestXRQueue(unittest.TestCase):
    def test_exact_anchor_and_clock_slack(self):
        rows, calls = data()
        result = report(rows, 2, {(12, 15): calls}, 0)
        self.assertEqual(result['matched'], 4)
        self.assertEqual(result['offset_ms'], [100, 100])
        self.assertEqual(result['request_to_callback_ms']['n'], 2)
        self.assertEqual(result['longest']['frame'], 2)
        means = result['mean_bounds_ms']
        self.assertEqual(means['release_to_end'], [2, 2])
        self.assertEqual(means['end_to_wait'], [5.5, 5.5])
        self.assertEqual(means['wait_to_locate'], [2, 2])
        self.assertEqual(means['outside_release_to_locate'], [0, 0])
        jitter = report(rows, 2, {(12, 15): calls})['mean_bounds_ms']
        for name, bounds in means.items():
            self.assertLessEqual(jitter[name][0], bounds[0])
            self.assertGreaterEqual(jitter[name][1], bounds[1])

    def test_slot_delay_can_cross_frame_start(self):
        stages = split(9, 11, (0, 2, 4, 6), (8, 10, 12, 14), 0, 0, 0)
        self.assertEqual(stages['release_to_end'], [0, 0])
        self.assertEqual(stages['end_to_wait'], [0, 0])
        self.assertEqual(stages['wait_to_locate'], [1, 1])
        self.assertEqual(stages['locate_to_entry'], [1, 1])
        stages = split(10.5, 11, (0, 2, 4, 6), (8, 10, 12, 14), 0, 0, 0)
        self.assertEqual(stages['locate_to_entry'], [.5, .5])

    def test_no_guess_on_ambiguous_or_incomplete_traces(self):
        rows, calls = data()
        with self.assertRaisesRegex(ValueError, 'Ambiguous'):
            report(rows, 2, {(1, 3): calls, (1, 4): calls})
        for seq in [calls[1:], calls[:6]+calls[7:], calls[:6]+calls[6:10]+calls[9:]]:
            with self.assertRaisesRegex(ValueError, 'No contiguous'):
                report(rows, 2, {(1, 2): seq})
        rows[2][2] -= 1
        with self.assertRaisesRegex(ValueError, 'No contiguous'):
            report(rows, 2, {(1, 2): calls})


if __name__ == '__main__':
    unittest.main()
