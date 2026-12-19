# SPDX-License-Identifier: GPL-2.0-only
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

from lineage_lab import activity_volume

HERE = Path(__file__).resolve().parent


class CompactActivities(unittest.TestCase):
    def test_size_and_digest_pins(self):
        original = activity_volume()
        self.assertEqual(original, activity_volume(False))
        self.assertEqual(original, (502468608, "7303bcbfc2a52eb4b1aeec48806233b5190698c481784afa37820318540c3912"))
        compact = activity_volume(True)
        self.assertEqual(compact, (482160640, "764990b003ae3f5907cdfc15daf53ec46d64db1eaeae9ffb57c9800975d9ab72"))
        self.assertEqual(original[0] - compact[0], 20307968)

    def test_flag_requires_activity_profile(self):
        command = [sys.executable, "-B", HERE / "lineage_lab.py", *(["unused"] * 6), "--compact-activities"]
        result = subprocess.run(command, capture_output=True, text=True)
        self.assertNotEqual(result.returncode, 0)
        self.assertIn("--compact-activities requires --activities", result.stderr)

    def test_reject_other_input_before_unpacking(self):
        with tempfile.TemporaryDirectory() as folder:
            src = Path(folder)
            (src / "framework.sqfs").write_bytes(b"other volume")
            dst = src / "out"
            result = subprocess.run(["bash", HERE / "repack-activities.sh", src, dst],
                                    capture_output=True, text=True)
            self.assertNotEqual(result.returncode, 0)
            self.assertIn("Expected original", result.stderr)
            self.assertFalse(dst.exists())


if __name__ == "__main__":
    unittest.main()
