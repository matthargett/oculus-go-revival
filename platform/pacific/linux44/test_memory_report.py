# SPDX-License-Identifier: GPL-2.0-only
import unittest

from memory_report import pss_mib, summarize


class MemoryReport(unittest.TestCase):
    def test_embedded(self):
        ticks = "".join(f"MEM_TICK {i}\n{10+i}.0 55.0\nMemAvailable: {i*1024} kB\n"
                        f"allocstall {i+3}\n" for i in range(5))
        sample = f"MEM_BEGIN sdk=34\n{ticks}MEM_END\nextra_free_kbytes=20480\nMEM_DONE\n"
        rows = list(summarize("other timing data\n" + sample*2))
        self.assertEqual(rows[0], rows[1])
        self.assertEqual(rows[0][:5], ["34", 10.0, 14.0, "", 2.0])
        self.assertEqual(rows[0][9:12], ["20480", "", 4])
        with self.assertRaises(ValueError):
            list(summarize(sample.replace("MEM_TICK 3", "MEM_TICK 4")))

    def test_process_totals(self):
        stock = "1,024K: org.gorevival.prism (pid 42 / activities)\n"
        demo = "3,072K: org.gorevival.xr14.dawn (pid 52 / activities)\n"
        rss = "Total RSS by OOM adjustment:\n" + demo
        self.assertEqual(pss_mib(stock + "MEM_DONE"), {"vulkan": 1.0})
        self.assertEqual(pss_mib(rss + "MEM_DONE"), {})
        guest = rss + "Total PSS by OOM adjustment:\n" + demo.replace("3,072", "2,048")
        self.assertEqual(pss_mib(guest + "MEM_DONE"), {"dawn": 2.0})
        self.assertEqual(pss_mib(guest + "TIMED OUT\nMEM_DONE"), {})


if __name__ == "__main__":
    unittest.main()
