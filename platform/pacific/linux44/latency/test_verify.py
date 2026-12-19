#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
import unittest
from verify import parse


def example():
    rows = ["latency rate=48000 channels=2 requestedMode=1 actualMode=0 capacity=4104",
            "latency written=396000 captured=401000 underruns=0 longestPollUs=6000"]
    for run, size in enumerate((4104,2052)):
        for i in range(32):
            rows.append(f"latency marker={run*32+i} offset=4096 queue=2000 delayUs={110000+i}")
        rows.append(f"latency profile={run} buffer={size} n=32 p50Us=110015 p95Us=110030 maxUs=110031 "
                    "queueP50Frames=2000 underruns=0 gaps=0 maxSlipFrames=0")
    return "\n".join(rows+["PASS software stereo timing","finished exit=0 signal=0"])


class TestTiming(unittest.TestCase):
    def test_known(self):
        self.assertEqual(parse(example())[4][1][3],110030)
    def test_reject(self):
        log = example()
        for old,new in [("exit=0","exit=137"),("marker=7 ","marker=4 "),
                        ("offset=4096","offset=8192"),("p95Us=110030","p95Us=110015"),
                        ("written=396000","written=0"),("buffer=2052","buffer=9999")]:
            with self.assertRaises(ValueError):
                parse(log.replace(old,new,1))

if __name__=="__main__":
    unittest.main()
