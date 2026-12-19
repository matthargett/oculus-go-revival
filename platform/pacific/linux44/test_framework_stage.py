# SPDX-License-Identifier: GPL-2.0-only
import hashlib
import io
import tempfile
import unittest

from check_framework import verify
from stage_framework import (BPF_DIR, BPF_OBJECTS, EPOCH, SERVICE_BINS, SERVICE_LINKS,
                             SERVICE_PATHS, check_service_header, check_services,
                             include, properties, verified)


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
                self.assertFalse(include(path, False, services=True))

    def test_required(self):
        for path in ("system/bin/bootstrap/linker64", "system/apex/com.android.runtime.apex"):
            self.assertTrue(include(path, False))
            self.assertTrue(include(path, True))
        for path in ("system/bin/app_process64", "system/framework/services.jar",
                     "system/framework/arm64/boot.art", "system/apex/com.android.art.apex",
                     "system/priv-app/SettingsProvider/SettingsProvider.apk"):
            self.assertTrue(include(path, False))
            self.assertFalse(include(path, True))

    def test_module_index(self):
        from stage_framework import MODULE_APK, MODULE_DIR, MODULE_PARENT, MODULE_SHA, check_metadata
        records = {MODULE_PARENT: ["5"], MODULE_DIR: ["5"],
                   MODULE_APK: ["0", 420, 0, 0, {}, 8615, MODULE_SHA]}
        for path in records:
            self.assertTrue(include(path, False, services=True, metadata=True))
            self.assertFalse(include(path, False, services=True))
            self.assertFalse(include(path, True, services=True, metadata=True))
        self.assertFalse(include(MODULE_APK + ".bak", False, services=True, metadata=True))
        check_metadata(records)
        records[MODULE_APK][6] = "0" * 64
        with self.assertRaises(ValueError):
            check_metadata(records)
        del records[MODULE_APK]
        with self.assertRaises(ValueError):
            check_metadata(records)

    def test_service_paths(self):
        self.assertEqual(len(SERVICE_PATHS), 19)
        for path in SERVICE_PATHS:
            with self.subTest(path=path):
                self.assertTrue(include(path, False, services=True))
                self.assertFalse(include(path, False))
                self.assertFalse(include(path, True, services=True))
        for path in ("system/bin/vold", "system/bin/storaged.rc", "system/bin/ip/other",
                     "system/bin/bpfloader.sh", "system/etc/bpf/unlisted.o",
                     "system/etc/bpf/gpuMem.so", "system/etc/bpf/subdir/gpuMem.o",
                     "system/etc/bpf/../bpf/gpuMem.o"):
            with self.subTest(path=path):
                self.assertFalse(include(path, False, services=True))

    def test_service_elf(self):
        arm = bytearray(64)
        arm[:7] = b"\x7fELF\x02\x01\x01"
        arm[16:20] = b"\x03\0\xb7\0"
        arm[52] = 64
        bpf = arm.copy()
        bpf[16:20] = b"\x01\0\xf7\0"
        for path, header, wrong in (("system/bin/ip", arm, bpf),
                                    ("system/etc/bpf/gpuMem.o", bpf, arm)):
            check_service_header(path, header)
            for bad in (wrong, header[:63], b"#!/system/bin/sh", b"\0"*64):
                with self.assertRaises(ValueError):
                    check_service_header(path, bad)
            for index in (4, 5, 16, 18, 52):
                bad = header.copy()
                bad[index] ^= 1
                with self.assertRaises(ValueError):
                    check_service_header(path, bad)

    def test_service_records(self):
        records = {p: ["0", 0o755, 0, 0, {}, 64, None, ""] for p in SERVICE_BINS | BPF_OBJECTS}
        records[BPF_DIR] = ["5", 0o755, 0, 0, {}, 0, None, ""]
        for path in SERVICE_LINKS:
            records[path] = ["2", 0o755, 0, 2000, {}, 0, None, "iptables"]
        check_services(records)
        for path in SERVICE_PATHS:
            missing = records.copy()
            del missing[path]
            with self.assertRaises(ValueError):
                check_services(missing)
        for path, index, value in (("system/bin/ip6tables", 7, "/system/bin/sh"),
                                   ("system/bin/storaged", 5, 0),
                                   ("system/etc/bpf/gpuMem.o", 0, "2"), (BPF_DIR, 0, "0")):
            bad = records.copy()
            bad[path] = records[path].copy()
            bad[path][index] = value
            with self.assertRaises(ValueError):
                check_services(bad)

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
