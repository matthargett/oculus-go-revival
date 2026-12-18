#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""Host tests using synthetic logs and ARM64 instructions only."""
from pathlib import Path
import runpy
import sys
import unittest
from audit import check_return
from result import MESSAGE, result

base = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(base))
avcs = runpy.run_path(str(base / "test.py"))
example = avcs["log"](avcs["EXAMPLE"])
line = "[    5.00001] " + MESSAGE
console = example.replace("[ 4.12345] pacific-lab: adsp AVCS_GET_STATE",
                          line + "\n[ 4.12345] pacific-lab: adsp AVCS_GET_STATE")


class TestBind(unittest.TestCase):
    def test_exact_match(self):
        self.assertEqual(result(console), MESSAGE)

    def test_reject(self):
        for log in (example, example + "\n" + line, console + "\n" + line,
                    console + "\nWARNING: CPU: 0", console.replace("=0", "=1"),
                    console.replace("-125", "-517"), console.replace("-125","0"),
                    console.replace("matched=1", "matched=0"),
                    console.replace("instantiated=0", "instantiated=1")):
            with self.assertRaises(ValueError):
                result(log)

    def test_return(self):
        code = "  10: 12800f80  mov w0, #-125\n  14: d65f03c0   ret\n"
        check_return(code)
        for bad in ("", code+code, code.replace("12800f80","52800000")):
            with self.assertRaises(ValueError):
                check_return(bad)


if __name__ == "__main__":
    unittest.main()
