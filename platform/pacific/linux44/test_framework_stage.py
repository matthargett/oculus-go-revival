# SPDX-License-Identifier: GPL-2.0-only
import hashlib
import io
import tempfile
import unittest

from check_framework import verify
from stage_framework import EPOCH, include, properties, verified


class FrameworkStage(unittest.TestCase):
    def test_filtered(self):
        for path in ("init", "init.environ.rc", "system/bin/init", "system/etc/init/odsign.rc",
                     "system/etc/fstab.postinstall", "vendor/etc/fstab.sailfish", "vendor/bin/hw/example",
                     "vendor/lib64/hw/bootctrl.msm8996.so", "system/lib64/android.hardware.boot@1.2.so",
                     "system/bin/update_verifier", "system/bin/update_engine", "system/bin/uncrypt",
                     "system/bin/recovery-refresh", "system/bin/mediaserver", "system/bin/app_process32",
                     "system/etc/firmware/blob", "system/etc/../bin/reboot", "system/lib/lib.so",
                     "system/framework/arm/boot.art", "system/priv-app/ManagedProvisioning/file.apk",
                     "system/system_ext/priv-app/LineageSetupWizard/file.apk", "system/bin/otapreopt_slot"):
            with self.subTest(path=path):
                self.assertFalse(include(path, False))
                self.assertFalse(include(path, True))

    def test_required(self):
        for path in ("system/bin/bootstrap/linker64", "system/apex/com.android.runtime.apex"):
            self.assertTrue(include(path, False))
            self.assertTrue(include(path, True))
        for path in ("system/bin/app_process64", "system/framework/services.jar",
                     "system/framework/arm64/boot.art", "system/apex/com.android.art.apex",
                     "system/priv-app/SettingsProvider/SettingsProvider.apk"):
            self.assertTrue(include(path, False))
            self.assertFalse(include(path, True))

    def test_properties(self):
        system = properties(b"ro.system.product.cpu.abilist=arm64-v8a,armeabi-v7a\n"
                            b"ro.system.product.cpu.abilist32=armeabi-v7a\nro.adb.secure=1\n"
                            b"ro.ota.allow_downgrade=true\n", False)
        self.assertEqual(system, b"ro.system.product.cpu.abilist=arm64-v8a\n"
                                 b"ro.system.product.cpu.abilist32=\nro.adb.secure=1\n")
        vendor = properties(b"ro.zygote=zygote64_32\nro.hardware.egl=adreno\n", True)
        self.assertIn(b"ro.zygote=zygote64\n", vendor)
        self.assertNotIn(b"ro.hardware.", vendor)
        self.assertNotIn(b"zygote64_32", vendor)

    def test_donor_mismatch(self):
        with tempfile.TemporaryFile() as image, self.assertRaises(ValueError):
            verified(image, "not a valid hash")

    def test_readback(self):
        raw = (f"/ D {EPOCH} 755 0 0\n/ x security.selinux=0tu:object_r:rootfs:s0\\000\n"
               f"file R {EPOCH} 644 0 2000 4 0 0\nfile x security.selinux=0tlabel\\000\n"
               "#\n# START OF DATA - DO NOT MODIFY\n#\ntest").encode()
        def check(data):
            records = {"file": ["0", 0o644, 0, 2000, {"security.selinux": b"label\0".hex()},
                                4, hashlib.sha256(b"test").hexdigest(), ""]}
            verify(io.BytesIO(data), records)
        check(raw)
        for bad in (raw[:-1], raw+b"x", raw.replace(b"test", b"TEST"), raw.replace(b"644", b"666"),
                    raw.replace(b"label", b"other"), raw.replace(b"2000", b"0")):
            with self.assertRaises(ValueError):
                check(bad)


if __name__ == "__main__":
    unittest.main()
