# SPDX-License-Identifier: GPL-2.0-only
import unittest
from cinema_intervals import guard
from test_cinema_timeline import fixture


class GuardTests(unittest.TestCase):
    def test_early_requested_target_can_still_be_valid(self):
        log, t, _ = fixture()
        report, rows = guard(log, t)
        self.assertEqual(report["verified_pairs"], 179)
        self.assertLess(rows[0]["present_minus_target_ns"], 0)
        self.assertEqual(report["long_intervals_ending_at"], [])
        for row in rows[1:]:
            self.assertEqual(row["previous_gap_ns"],
                             row["target_gap_ns"]+row["delay_change_ns"])

    def test_impossible_and_submicrosecond_present(self):
        log, t, r = fixture()
        launch = 12000000123+86000*1000
        for offset, reason in ((-1, 'before_release'), (999, 'uncertain_release')):
            report, rows = guard(log, t.replace(r[0].split()[1], str(launch+offset)))
            self.assertEqual(report["rejected"], {reason: 1})
            self.assertEqual(report["verified_pairs"], 178)
            self.assertNotIn('previous_gap_ns', rows[1])

    def test_missing_log_or_missing_present(self):
        log, t, r = fixture()
        for n, source in enumerate([log.replace("movie sample frame=10 ", "omitted "),
                                     t.replace(r[10]+'\n', '')]):
            report, rows = guard(source, t) if n == 0 else guard(log, source)
            self.assertEqual(report["excluded_pairs"], 2)
            self.assertNotIn('previous_gap_ns', next(row for row in rows if row.get("frame") == 11))
            self.assertEqual(report["long_intervals_ending_at"], [])

    def test_shared_fence_and_repeated_target(self):
        log, t, r = fixture()
        shared, _ = guard(log, t.replace(r[10].split()[1], r[9].split()[1]))
        self.assertEqual(shared['rejected'], {'shared_present': 1})
        self.assertEqual(shared['excluded_pairs'], 3)
        repeated, _ = guard(log, t.replace(r[10].split()[0], r[9].split()[0]))
        self.assertEqual(repeated['rejected'], {'reused_target': 2})
        self.assertEqual(repeated['excluded_pairs'], 3)

    def test_unrelated_runs_and_corrupt_samples(self):
        log, t, _ = fixture()
        for bad in (log.replace("12000000123", "10000000123"),
                    log.replace("frame=1 ", "frame=2 "),
                    log.replace("release_us=86000", "release_us=1000"),
                    log.replace("exact_callbacks=true", "exact_callbacks=false")):
            with self.assertRaises(ValueError):
                guard(bad, t)


if __name__ == '__main__':
    unittest.main()
