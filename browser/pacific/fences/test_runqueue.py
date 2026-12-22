# SPDX-License-Identifier: BSD-3-Clause
import unittest
from runqueue import intervals


class Scheduling(unittest.TestCase):
    def test_task_names_and_bounds(self):
        samples = ['0 22 23 0 0 0 0 test task', '1 22 23 0 10 21 3 test task',
                   '2 22 23 0 16 42 5 test task', '3 22 23 0 30 50 7 test task']
        self.assertEqual(intervals(samples, 1, 2), {(22, 23, 0, 'test task'): [1, 6, 21, 2]})

    def test_incomplete_and_reset(self):
        samples = ['invalid sample', '1 2 3 0 10 20 30 x', '2 2 3 0 1 1 1 x',
                   '3 2 3 -8 2 2 2 x', '6 2 3 -8 5 5 5 x']
        self.assertFalse(intervals(samples, 1, 6))
