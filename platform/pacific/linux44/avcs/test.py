#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""Host tests only. Synthetic messages exercise the result parser."""
import runpy
import unittest
from pathlib import Path
from tempfile import TemporaryDirectory
from relink import flags

check_console = runpy.run_path(str(Path(__file__).with_name("check-result.py")))["check_console"]
EXAMPLE = """adsp initial=OFFLINING
adsp after request=ONLINE
adsp online samples=20 crashes=0
adsp AVCS_GET_STATE=5 modules=all
adsp AVCS rc=0
adsp released=OFFLINE
adsp rc=0
worker exit 0"""
def log(text):
    return "\n".join("[ 4.12345] pacific-lab: " + line for line in text.splitlines())

class TestAVCS(unittest.TestCase):
    def test_module_states(self):
        for state in ("5 modules=all", "1 modules=static"):
            text = log(EXAMPLE.replace("5 modules=all", state))
            self.assertEqual(check_console(text), "adsp AVCS_GET_STATE="+state)

    def test_bad_lifecycle(self):
        for change in ("adsp AVCS_GET_STATE=5 modules=all", "adsp after request=ONLINE",
                       "adsp AVCS rc=0", "adsp released=OFFLINE", "worker exit 0"):
            with self.assertRaises(ValueError):
                check_console(log(EXAMPLE.replace(change, "")))
        for text in (EXAMPLE+"\n"+EXAMPLE, EXAMPLE+"\nworker deadline after 25s",
                     EXAMPLE.replace("crashes=0", "crashes=1"),
                     EXAMPLE.replace("GET_STATE=5 modules=all","GET_STATE=0 no confirmed APR reply"),
                     EXAMPLE.replace("adsp rc=0", "adsp rc=-5")):
            with self.assertRaises(ValueError):
                check_console(log(text))

    def test_compiler_flags(self):
        with TemporaryDirectory() as td:
            f = Path(td)/".probe.o.cmd"
            f.write_text("cmd := clang -Wp,-MD,path/to/deps -D__KERNEL__ -c -o old.o old.c\n")
            self.assertEqual(flags(f.parent, f.name), ["-D__KERNEL__"])
            f.write_text("cmd := clang -Wp,-MD,x -MFshared -c -o old.o old.c\n")
            with self.assertRaises(SystemExit):
                flags(f.parent, f.name)

if __name__ == "__main__":
    unittest.main()
