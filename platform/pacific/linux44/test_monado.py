# SPDX-License-Identifier: MIT
import hashlib
import json
from pathlib import Path
import tempfile
from types import SimpleNamespace
import unittest

from lineage_lab import monado_pair, stage_monado


class MonadoPair(unittest.TestCase):
    def setUp(self):
        tmp = tempfile.TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        self.dir = Path(tmp.name)
        self.client = self.dir / "libpacificxr.so"
        self.client.write_bytes(b"\x7fELF\x02\x01\x01" + bytes(9) + b"\x03\x00\xb7\x00")
        self.service = self.dir / "monado-service.apk"
        self.service.write_bytes(b"PK\x03\x04")
        self.args = SimpleNamespace(activities=True, imu_calibrate=True, imu_reader_sha256="a"*64,
                                    monado_dir=self.dir, monado_sha256=self.pins())

    def pins(self):
        return [hashlib.sha256(p.read_bytes()).hexdigest() for p in (self.client, self.service)]

    def test_off_by_default(self):
        self.assertIsNone(monado_pair(SimpleNamespace()))

    def test_immutable_staging(self):
        pair = monado_pair(self.args)
        self.client.unlink()
        self.service.unlink()
        files = {}
        spec = []
        stage_monado(pair, spec, lambda path, data, mode: files.update({path: (data, mode)}))
        self.assertEqual(files["framework-ld/pacific-openxr/base.apk"], (pair[1], 0o444))
        manifest = json.loads(files["framework-ld/activity-etc/openxr/1/active_runtime.aarch64.json"][0])
        self.assertEqual(manifest["runtime"]["library_path"], "/data/pacific-openxr/libpacificxr.so")
        self.assertEqual(files["framework-ld/pacific-openxr/libpacificxr.so"], (pair[0], 0o444))

    def test_wrong_digest_or_architecture(self):
        self.client.write_bytes(b"not an ELF")
        with self.assertRaisesRegex(ValueError, "unexpected libpacificxr"):
            monado_pair(self.args)
        self.args.monado_sha256 = self.pins()
        with self.assertRaisesRegex(ValueError, "arm64"):
            monado_pair(self.args)

    def test_missing_inputs(self):
        for key in ("monado_dir", "monado_sha256", "activities", "imu_calibrate", "imu_reader_sha256"):
            args = SimpleNamespace(**vars(self.args))
            setattr(args, key, None)
            with self.assertRaises(ValueError):
                monado_pair(args)
