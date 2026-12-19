#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""Exercise pull-screen on a private simulated transport. No device access."""
import os
from pathlib import Path
from subprocess import run
from tempfile import TemporaryDirectory
import unittest

HELPER = Path(__file__).resolve().with_name("pull-screen")
ADB = """#!/bin/sh
set -eu
test "$1" = -s && test "$2" = PACIFICRAM || exit 1
shift 2
file=/data/local/tmp/capture-gles.raw
case "$*" in
    "shell uname -r") echo "$KVER" ;;
    "shell id -u") echo 2000 ;;
    "shell getprop ro.build.version.sdk") echo 34 ;;
    "pull -Z $file dest."*) cp raw "$4";;
    "shell toybox sha256sum $file") shasum -a 256 "$SOURCE" ;;
    "shell test -f $file && test ! -L $file && toybox rm $file") touch removed ;;
    *) exit 4 ;;
esac
"""

class Transfer(unittest.TestCase):
    def setUp(self):
        tmp = TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        self.root = Path(tmp.name)
        adb = self.root / "adb"
        adb.write_text(ADB)
        adb.chmod(0o700)
        self.raw = self.root / "raw"
        with self.raw.open("wb") as f:
            f.truncate(14745616)
        self.dest = self.root / "dest"

    def copy(self, success, kernel="4.4.302-pacific", source="raw", tag="gles"):
        proc = run(["bash", HELPER, tag, "dest"], cwd=self.root,
                   env=dict(os.environ, PATH=f"{self.root}:{os.environ['PATH']}",
                            KVER=kernel, SOURCE=source))
        self.assertEqual(proc.returncode == 0, success)
        self.assertEqual((self.root / "removed").exists(), success)
        self.assertFalse(list(self.root.glob("dest.*")))

    def test_copy(self):
        self.copy(True)
        self.assertEqual(self.dest.read_bytes(), self.raw.read_bytes())

    def test_bad_input(self):
        self.copy(False, kernel="3.18.31")
        self.copy(False, tag="../film")
        self.copy(False, source="adb")
        self.raw.write_bytes(b"short")
        self.copy(False)
        self.assertFalse(self.dest.exists())

    def test_preserve(self):
        self.dest.write_bytes(b"keep")
        self.copy(False)
        self.assertEqual(self.dest.read_bytes(), b"keep")

if __name__ == "__main__":
    unittest.main()
