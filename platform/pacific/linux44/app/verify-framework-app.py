#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""Check a private transcript from the RAM-only app_process supervisor."""
import argparse
from pathlib import Path
import re


def verify(text, mode="lite-native"):
    variants = ("pixel", "gles", "dawn")
    packages = ("org.gorevival.prism", "org.gorevival.prism.gles", "org.gorevival.prism.dawn")
    render = mode == "render"
    if render:
        mode = "lite-native"
    native = mode != "full"
    lines = text.splitlines()
    counts = [s for s in lines if re.fullmatch(r"pacific-app classpath lengths [1-9][0-9]* [1-9][0-9]*", s)]
    if len(counts) != 1:
        raise ValueError("missing or mixed classpaths")
    expected = [f"prism-{kind}.apk: OK" for kind in variants] if native else []
    expected += [
        "pacific-app deriving classpaths",
        counts[0],
        "pacific-app entered uid=2000 sdk=34 arch=aarch64",
        "pacific-app framework Parcel and android:string/ok verified",
    ]
    if mode in ("lite-native", "assets-native"):
        for package in packages:
            expected.append(f"pacific-app manifest {package} sdk=25 target=25 NativeActivity prism vr_only")
            if mode == "lite-native":
                expected.append(f"pacific-app ApkLite {package} version=1")
        expected.append("PACIFIC_APKLITE_OK" if mode == "lite-native" else "PACIFIC_ASSETS_OK")
    else:
        expected += [f"pacific-app parsed {name} sdk=25 target=25 NativeActivity arm64" for name in packages]
        expected.append("PACIFIC_FRAMEWORK_OK")
    if native:
        for kind in variants:
            expected += ["pacific-native resolved ANativeActivity_onCreate",
                         "pacific-native resolved xrGetInstanceProcAddr"]
            if kind == "pixel":
                expected.append("pacific-native resolved vkGetInstanceProcAddr")
            expected.append(f"pacific-native linked prism-{kind}.apk")
            if render:
                tag = {"pixel":"VULKAN", "gles":"GLES", "dawn":"DAWN_GLES"}[kind]
                rows = re.findall(rf"^APK_{tag} frame=([012]) eyes=1280x1440x2 hash=([0-9a-f]{{8}})/([0-9a-f]{{8}}) changed=([0-9]+)$",
                                  text, re.MULTILINE)
                if ([r[0] for r in rows] != list("012") or rows[0][1:] != rows[2][1:]
                        or any(a==b or not 1843 < int(d) <= 1843200 for _,a,b,d in rows)
                        or any(rows[0][e]==rows[1][e] for e in (1,2))):
                    raise ValueError(f"invalid stereo output for {kind}")
                expected.append(f"pacific-native rendered prism-{kind}.apk")
        expected.append("PACIFIC_NATIVE_LINK_OK")
        if render:
            expected.append("PACIFIC_RENDER_OK")
    expected.append("finished exit=0 signal=0")
    prefixes = ("pacific-app ", "pacific-native ", "prism-", "PACIFIC_", "finished exit=")
    if [s for s in lines if s.startswith(prefixes)] != expected:
        raise ValueError("incomplete, failed, or mixed framework run")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("log", type=Path)
    modes = parser.add_mutually_exclusive_group()
    for mode in ("lite-native", "assets-native", "full", "native", "render"):
        modes.add_argument("--" + mode, dest="mode", action="store_const", const=mode)
    args = parser.parse_args()
    mode = args.mode or "lite-native"
    verify(args.log.read_text(errors="replace"), mode)
    print(f"Android 14 framework test passed for all three Prism packages ({mode})")
