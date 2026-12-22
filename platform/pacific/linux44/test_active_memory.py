# SPDX-License-Identifier: GPL-2.0-only
import unittest
from active_memory import FIELDS, VM, counters, host_requests, measure, window


class Reports(unittest.TestCase):
    def test_activity_avoids_later_ticks(self):
        body = "BEGIN_PMU\n120.47 234.22\nSF_BEGIN\n111 222 333\nSF_END\n141.45 255.5\n"
        self.assertEqual(window(body + "MEM_BEGIN sdk=34\n142.20 261.11\n"), (120.47, 141.45))
        self.assertEqual(window(body.replace("BEGIN_PMU", "BEGIN_TEST")), (120.47, 141.45))
        for text in (body + body, body.replace("141.45", "118.00"), "BEGIN_PMU\n1.2 2.3"):
            with self.assertRaises(ValueError):
                window(text)

    def test_movie_uses_the_actual_clip(self):
        text = ("PacificCinema movie first open_ns=2000000000 frame=0 rendered_us=700000\n"
                "PacificCinema movie last frame=179 rendered_us=6700000\n"
                "PacificCinema CODEC_COMPLETE direct audio_steady_and_queued=true exact_callbacks=true\n")
        self.assertEqual(window(text, True), (2.7, 8.7))
        with self.assertRaises(ValueError):
            window(text.replace("callbacks=true", "callbacks=false"), True)

    def test_complete_host_timing(self):
        epoch = "[   11.5] pacific-fw: host backing pid=529 bytes=502468608"
        log = "0.040 chunk=0 requests=1 unique=1 bytes=131072\nstopped 1 131072 1\n"
        self.assertEqual(host_requests(epoch, log), [11.54])
        for invalid in ("", log.replace("stopped", "interrupted"), log.replace("=1 ", "=2 ")):
            with self.assertRaises(ValueError):
                host_requests(epoch, invalid)

    def test_interval_medians_and_counter_brackets(self):
        samples = [(t, {k: 1024 * t for k in FIELDS}) for t in range(1, 5)]
        events = [(t, {k: t for k in VM}) for t in range(1, 5)]
        row = measure("vulkan", 1.6, 3.1, samples, events, [1.5, 2.5, 4.0])
        self.assertEqual(row["MemAvailable_median_MiB"], 2.5)
        self.assertEqual(row["MemFree_min_MiB"], 2)
        self.assertEqual(row["bracket_pgmajfault"], 3)
        self.assertEqual((row["vm_from_s"], row["vm_to_s"]), (1, 4))
        self.assertEqual((row["host_reads"], row["host_reads_with_margin"]), (1, 2))
        missing = measure("home", 2.1, 2.9, samples, events)
        self.assertEqual((missing["samples"], missing["MemFree_min_MiB"]), (0, ""))
        for left, right in ((.5, 3.5), (2, 5)):
            with self.assertRaises(ValueError):
                measure("dawn", left, right, samples, events)

    def test_counter_schema(self):
        self.assertEqual(counters("2.2 x:1024", ["x"]), [(2.2, {"x": 1024})])
        for invalid in ("", "1.1 y:1", "1.2 x:2\n1.1 x:3"):
            with self.assertRaises(ValueError):
                counters(invalid, ["x"])


if __name__ == "__main__":
    unittest.main()
