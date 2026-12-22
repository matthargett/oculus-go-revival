# SPDX-License-Identifier: MIT
import unittest

from audit import SLOP, audit
from missed import report
from ready_check import exclude_one
from test_audit import block
from test_timing import event, row


class Ready(unittest.TestCase):
    def setUp(self):
        self.frames = [event(i, i) for i in range(1, 6)]
        self.log = ''.join(map(row, self.frames))
        self.original = block(*self.frames)
        self.w = self.frames[2]
        self.repeat = self.original.replace(f" {self.w.acquire}\n",
                                             f" {self.w.desired - SLOP}\n")

    def test_leave_two_intervals_out(self):
        with self.assertRaisesRegex(ValueError, "invalid acquisition"):
            list(audit(self.log, self.repeat, 0))
        view, proof = exclude_one(self.log, self.repeat, 0, self.w.system)
        self.assertEqual(proof["native_acquire_ns"], self.w.acquire)
        self.assertEqual(proof["line"], 5)
        covered, = audit(self.log, view, 0)
        self.assertEqual((covered["paired"], covered["presented"], covered["missing_scans"]),
                         (2, 4, 0))
        self.assertEqual(self.repeat.splitlines()[4].split()[2], str(self.w.desired - SLOP))

    def test_wrong_value_or_prior_fence(self):
        for sf in (self.original,
                   self.repeat.replace(str(self.w.present), str(self.w.present + 1)),
                   self.repeat.replace(f" {self.w.desired - SLOP}\n",
                                       f" {self.w.desired - SLOP - 1}\n"),
                   self.repeat.replace(str(self.frames[1].present), '88'),
                   self.repeat + self.repeat,
                   self.repeat.replace(str(self.w.desired - SLOP) + " ",
                                       "SURFACE 2 SurfaceView[Monado](BLAST)#17\n" +
                                       str(self.w.desired - SLOP) + " ")):
            with self.assertRaises(ValueError):
                exclude_one(self.log, sf, 0, self.w.system)
        for w in (self.w._replace(status=1), self.w._replace(first=self.w.latch-1),
                  self.w._replace(submit=self.w.desired - SLOP),
                  self.w._replace(acquire=self.w.present+1)):
            with self.assertRaises(ValueError):
                exclude_one(self.log.replace(row(self.w), row(w)), self.repeat, 0, self.w.system)
        with self.assertRaises(ValueError):
            exclude_one(self.log.replace(row(self.frames[3]), ""), self.repeat, 0, self.w.system)

    def test_explicit_session(self):
        log = self.log + 'PacificM window present=1\n' + ''.join(
            row(event(i, i)) for i in range(6, 11))
        with self.assertRaises(ValueError):
            report(log, self.original)
        with self.assertRaises(ValueError):
            report(log, self.original, window=2)
        with self.assertRaises(ValueError):
            report(log + "DirectAHB window=1,2\n", self.original, window=0)
        self.assertEqual(report(log, self.original, window=0)["covered"], 5)
        with self.assertRaises(ValueError):
            exclude_one(log, self.repeat, 1, self.w.system)
