# SPDX-License-Identifier: Apache-2.0
import unittest
from rate_report import summarize


class RateChecks(unittest.TestCase):
    samples = """MDSS BEGIN 1000
MDSS 2000 2050 60
MDSS 13890888 13890930 60
MDSS 27779776 27780000 60
MDSS 55557552 55557639 72
MDSS 72224219 72224308 72
MDSS END 5
"""

    def test_distinguish_hints(self):
        result = summarize(self.samples)
        self.assertEqual(result["intervalsWithin5PctByHz"], {60: 1, 72: 2, 0: 1})
        self.assertEqual(result["longestDirectRun"], {60: 1, 72: 2})
        self.assertEqual(result["dynamicFpsRuns"], [(60, 3), (72, 2)])

    def test_after_is_not_active(self):
        window = """LAYER=SurfaceView[org.gorevival.xr14.cap](BLAST)#23
SF_BEGIN
13888888
1 2000 1999
1 13890888 13890888
1 9223372036854775807 123
SF_END
"""
        result = summarize(window + self.samples)
        self.assertEqual(result["callbacksInside"]["mdssCallbacks"], 2)
        self.assertEqual(result["callbacksAfter"]["mdssCallbacks"], 3)
        self.assertEqual(result["callbacksInside"]["longestDirectRun"][60], 0)
        with self.assertRaises(ValueError):
            summarize(window + window.replace("#23", "#24") + self.samples)

    def test_no_events(self):
        self.assertIsNone(summarize("MDSS BEGIN 123\nMDSS END 0\n")["medianIntervalNs"])

    def test_malformed(self):
        for bad in (self.samples[:-3], self.samples * 2,
                    self.samples.replace("2000 2050", "3000 2050"),
                    self.samples.replace("END 5", "END 6")):
            with self.assertRaises(ValueError):
                summarize(bad)


if __name__ == "__main__":
    unittest.main()
