# SPDX-License-Identifier: BSD-3-Clause
"""Host-only shell smoke test with a disposable filesystem and command stubs."""
from pathlib import Path
import subprocess
import tempfile
import unittest


class LaunchTest(unittest.TestCase):
    def test_disposable_guest_only(self):
        for scenario, previous in (("normal", "0"), ("normal", "1"), ("normal", "null"),
                                   ("fail", "0"), ("existing", "0"), ("sdk", "0"), ("disk", "0")):
            with self.subTest(case=scenario, previous=previous), tempfile.TemporaryDirectory() as tmp:
                self.exercise(Path(tmp), scenario, previous)

    def test_angle_xr(self):
        with tempfile.TemporaryDirectory() as tmp:
            self.exercise(Path(tmp), "normal", "1", angle=True)

    def test_webgpu_probe_is_opt_in(self):
        for angle in (False, True):
            with self.subTest(angle=angle), tempfile.TemporaryDirectory() as tmp:
                self.exercise(Path(tmp), "normal", "1", angle=angle, unsafe=True)
        for scenario in ("sdk", "disk", "existing", "no_layers", "fail"):
            with self.subTest(scenario=scenario), tempfile.TemporaryDirectory() as tmp:
                self.exercise(Path(tmp), scenario, "0", unsafe=True)

    def exercise(self, root, scenario, previous, angle=False, unsafe=False):
        (root / "apptest").mkdir()
        (root / "apks").mkdir()
        for name in ("WebSamples.apk", "samples.zip", "everest.mp4"):
            (root / "apks" / name).touch()
        (root / "previous").write_text(previous)
        fs = "ext4" if scenario == "disk" else "tmpfs"
        (root / "mounts").write_text(f"tmpfs /data {fs} rw 0 0\n")
        (root / "uptime").write_text("309.4 1000.1\n")
        flags = root / "chrome-command-line"
        if scenario == "existing":
            flags.write_text("keep")

        def script(path, body):
            (root / path).write_text("#!/bin/sh\n" + body)
            (root / path).chmod(0o700)

        script("toybox", """case "$1" in
id) echo 2000 ;;
uname) echo 4.4.302-pacific ;;
timeout) shift; if test "$1" = -s; then shift 2; fi; shift; "$@" ;;
chmod) shift; /bin/chmod "$@" ;;
rm) shift; /bin/rm "$@" ;;
grep) shift; /usr/bin/grep "$@" ;;
*) exit 3 ;;
esac
""")
        script("getprop", """case "$1" in
ro.build.type) echo userdebug ;;
ro.build.version.sdk) if test "$CASE" = sdk; then echo 25; else echo 34; fi ;;
esac
""")
        script("cmd", """echo "$*" >>"$PATH/calls"
case "$*" in
"activity start"*)
    /bin/cp "$PATH/chrome-command-line" "$PATH/flags"
    test "$CASE" != fail ;;
"settings get global adb_enabled") /bin/cat "$PATH/previous" ;;
"settings put global adb_enabled "*) printf %s "$5" >"$PATH/previous" ;;
"settings delete global adb_enabled") printf %s null >"$PATH/previous" ;;
*) exit 0 ;;
esac
""")
        script("dumpsys", 'echo "XRSAMPLE served:page.html"')
        source = Path(__file__).with_name("launch.sh").read_text()
        for old, new in (("/data/local/tmp", root), ("/system/bin", root),
                         ("/dev/block/bootdevice", root / "missing"),
                         ("/proc/uptime", root / "uptime"), ("/proc/self/mounts", root / "mounts")):
            source = source.replace(old, str(new))
        script("check", source)
        result = subprocess.run(["/bin/sh", "check", *(["--angle-xr"] if angle else []), *(["--layers"] if scenario != "no_layers" else []),
                                 *(["--unsafe-webgpu-probe"] if unsafe else []),
                                 "--everest", "--substitute",
                                 "--media-binding", "--frame-rate"],
                                cwd=root, env={"CASE": scenario}, capture_output=True, timeout=10)
        self.assertEqual(result.returncode == 0, scenario == "normal", result.stderr)
        if scenario == "existing":
            self.assertEqual(flags.read_text(), "keep")
        else:
            self.assertFalse(flags.exists())
        if scenario in ("normal", "fail"):
            self.assertEqual((root / "previous").read_text(), "1")
            options = (root / "flags").read_text().split()
            self.assertFalse(any(f.startswith(("--use-angle=", "--use-gl=")) for f in options))
            self.assertEqual("--use-cmd-decoder=passthrough" in options, angle)
            self.assertEqual(options.count("--enable-unsafe-webgpu"), int(unsafe))
            self.assertEqual(options.count("--enable-webgpu-developer-features"), 1)
            self.assertFalse(any(f.startswith(("--disable-dawn-features", "--enable-dawn-features"))
                                 for f in options))
            features = "--enable-features=OpenXR,WebXRWebGPUBinding,WebXRLayers"
            if angle:
                features += ",DefaultANGLEVulkan,SkipVulkanBlocklist"
            self.assertEqual([f for f in options if f.startswith("--enable-features=")], [features])
            self.assertIn("--enable-blink-features=WebXRMediaBinding,WebXRFrameRate",
                          (root / "flags").read_text())
            self.assertIn("--ez everest true --ez substitute true", (root / "calls").read_text())
        else:
            self.assertFalse((root / "calls").exists())
            self.assertEqual((root / "previous").read_text(), previous)
