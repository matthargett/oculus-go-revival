#!/usr/bin/env python3
# SPDX-License-Identifier: BSD-3-Clause
"""Compile the exact patched capability expression, without Vulkan or ANGLE."""
import os
from pathlib import Path
import subprocess
import tempfile


def check():
    patch = Path(__file__).with_name("native.patch").read_text()
    hunk = patch.split("@@\n", 1)[1].split("--- a/", 1)[0]
    cpp = "\n".join(line[1:] for line in hunk.splitlines() if line.startswith(("+", " ")))
    gate = cpp[cpp.index("bool useDefaultLinesForMultiview"):cpp.index("mNativeExtensions.multiview2OVR")]
    source = """
#include <cassert>
struct Flag { bool enabled; };
int main() {
    for (unsigned mask = 0; mask < 256; ++mask) {
        auto IsAndroid = [&]() { return (mask & 1) != 0; };
        struct { unsigned vendorID, deviceID, driverVersion; } mPhysicalDeviceProperties{
            mask & 2 ? 0x5143u : 0x5144u,
            mask & 4 ? 0x05030004u : 0x05030003u,
            mask & 8 ? 0x80180000u : 0x80181111u};
        struct { Flag supportsImageFormatList, supportsMultiview, bresenhamLineRasterization; }
            mFeatures{{bool(mask & 16)}, {bool(mask & 32)}, {bool(mask & 64)}};
        struct { unsigned maxMultiviewViewCount; } mMultiviewProperties{mask & 128 ? 2u : 1u};
        (void)IsAndroid;
        (void)mPhysicalDeviceProperties;
        (void)mMultiviewProperties;
        struct { bool multiviewOVR; } mNativeExtensions;
""" + gate + """
        bool expected = (mask & 32) && (mask & 64);
#ifdef ANGLE_PACIFIC_MULTIVIEW_TEST
        expected |= (mask & 191) == 191;
#endif
        assert(expected == mNativeExtensions.multiviewOVR);
    }
}
"""
    with tempfile.TemporaryDirectory() as tmp:
        exe = Path(tmp) / "gate"
        for flags in ([], ["-DANGLE_PACIFIC_MULTIVIEW_TEST"]):
            subprocess.run([os.getenv("CXX", "c++"), "-std=c++17", "-Wall", "-Werror",
                            *flags, "-x", "c++", "-", "-o", exe], input=source, text=True, check=True)
            subprocess.run([exe], check=True)
    print("Passed 256 combinations each with the GN test switch off and on")


if __name__ == "__main__":
    check()
