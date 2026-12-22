# SPDX-License-Identifier: GPL-2.0-only
import hashlib
from pathlib import Path
from tempfile import TemporaryDirectory
from types import SimpleNamespace
import unittest
from unittest.mock import patch
from lineage_lab import Lineage, VENUS_FIRMWARE


class VenusProbe(unittest.TestCase):
    def setUp(self):
        tmp = TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        self.d = Path(tmp.name)
        self.args = SimpleNamespace(kgsl=True, activities=True, framework="services",
                                    imu_reader=None, imu_calibrate=False)
        self.path = "/soc/qcom,venus@ce0000"
        self.matches = {"qcom,pil-tz-generic"}

    def test_only_opt_in(self):
        self.assertFalse(Lineage(self.args).retain(self.path, self.matches))
        self.args.venus_probe = self.d
        self.args.activities = False
        with self.assertRaisesRegex(ValueError,"activities"):
            Lineage(self.args)

    def test_confirmed_bytes_only(self):
        self.args.venus_probe = self.d
        with self.assertRaisesRegex(ValueError,"missing Venus"):
            Lineage(self.args)
        digests = {}
        for name in VENUS_FIRMWARE:
            (self.d/name).write_bytes(name.encode())
            digests[name] = hashlib.sha256(name.encode()).hexdigest()
        with self.assertRaisesRegex(ValueError,"mismatched Venus"):
            Lineage(self.args)
        with patch.dict(VENUS_FIRMWARE, digests):
            probe = Lineage(self.args)
            f = self.d / "venus.mdt"
            f.unlink()
            f.symlink_to("venus.b00")
            self.assertEqual(probe.venus["venus.mdt"], b"venus.mdt")
            with self.assertRaisesRegex(ValueError,"missing Venus"):
                Lineage(self.args)
            self.assertTrue(probe.retain(self.path, self.matches))
            self.assertFalse(probe.retain(self.path, {"other"}))
            self.assertFalse(probe.retain(self.path, self.matches | {"other"}))
            self.assertFalse(probe.retain("/soc/qcom,lpass@9300000", self.matches))
