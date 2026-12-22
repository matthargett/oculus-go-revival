#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""Verify Android 14 HAL headers and one local Lineage bridge before use."""
import base64
import hashlib
from pathlib import Path
import sys
import urllib.request

HEADERS = {
    "cutils/native_handle.h": "af0277ffd3756c4c1047071742c362ef1b3f036552eefad98980266fc4660e9c",
    "hardware/hardware.h": "05cc2f0108d6c87e36384380559943d34acd104e3c2ade9aeba4415cfb23aee8",
    "hardware/sensors-base.h": "4b20aee3f4a501d0ab745218b2fbb9210ad46b65713b0a6836565d510953c6cb",
    "hardware/sensors.h": "b00b9832a47147abcf20f1ed6f30b25685ba75af6514ce3069c5f75c774c6a38",
    "system/graphics-base-v1.0.h": "1950723d8660b2c00cf5685f51031e79af0814ad4c00b94ef48caf4af3646d1f",
    "system/graphics-base-v1.1.h": "8e22bfdc66a7ec548e972238b53e827574303ea3c066a7cd4e9708159b5b6d39",
    "system/graphics-base-v1.2.h": "37cc94dc65e7cd6cf370332c7c580a831f53b3a8e80b701a6c5777caf54e3b4f",
    "system/graphics-base.h": "58dadf516c74c48ebf0ca652f5eb5fb15a0f432fe7b4d18888bf36b42444fa4a",
    "system/graphics-sw.h": "957e089937f69aee425c4a2de7995ab42bfbee606567963af625fa429e7f5497",
    "system/graphics.h": "3ad78e6b394e080fb034e1ae4ff6f893e2ecf6c093235990b3d9e8d0daf8250d",
}
MODULE = "android.hardware.sensors@1.0-impl.so"
BRIDGE = "bc79b4dde35a4a025d6fe8a3f506dd34c96e32508975bc15152d12eaa0f890c2"


def write(path, data, expected):
    if hashlib.sha256(data).hexdigest() != expected:
        raise ValueError(f"Unexpected digest for {path.name}")
    path.parent.mkdir(parents=True, exist_ok=True)
    with path.open("xb") as output:
        output.write(data)


def stage(vendor, dest):
    if vendor.name == MODULE:
        # Reuse a privately extracted copy when space is limited.
        bridge = vendor.read_bytes()
    else:
        sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
        from stage_framework import VENDOR, verified
        with vendor.open("rb") as image:
            bridge = verified(image, VENDOR).get("/lib64/hw/" + MODULE).open().read()
    write(dest / MODULE, bridge, BRIDGE)
    projects = {"hardware": ("hardware/libhardware", ""),
                "system": ("system/core", "libsystem/"),
                "cutils": ("system/core", "libcutils/")}
    for name, digest in HEADERS.items():
        project, prefix = projects[name.split("/")[0]]
        url = (f"https://android.googlesource.com/platform/{project}/+/"
               f"refs/heads/android14-release/{prefix}include/{name}?format=TEXT")
        with urllib.request.urlopen(url, timeout=30) as source:
            data = base64.b64decode(source.read())
        write(dest / "headers" / name, data, digest)


if __name__ == "__main__":
    stage(Path(sys.argv[1]), Path(sys.argv[2]))
