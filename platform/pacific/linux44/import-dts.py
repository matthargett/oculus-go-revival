#!/usr/bin/env python3
"""Import the twelve Pacific board files, retaining the donor's SoC bindings."""

import argparse
import hashlib
from pathlib import Path

DTS = Path("arch/arm/boot/dts/qcom")
# Oculus 9475755c1a328a7b873721897ef339a8ad35c86a. Preserve source notices.
SOURCE_SHA256 = {
    "batterydata-itech-3001mah.dtsi": "c5ff04b84ac0c9319004ad4cf325819281da39f374f18bd7d659f721aacaf722",
    "batterydata-itech-3002mah.dtsi": "b783f00d848ddc9be2e6daa949bf82cde4a521015625d25a230dcc119fd88653",
    "batterydata-itech-3003mah.dtsi": "86b758dcf38804cd4207b909d7eda921f230ea1efcbb77e23dc01303c5a99ae5",
    "batterydata-itech-3004mah.dtsi": "572c99a265dae863f407a0173bee59be4e329ccf5eb3549af5c56ad33049b67b",
    "batterydata-itech-3005mah.dtsi": "cb66de9f9a1a1558580ea8947cb0e82fe9937be97798e2e67f41c3be515d51ef",
    "batterydata-itech-3006mah.dtsi": "3de6b14b05be907b9bde399fdb29daac9497db901669018f09744469e25aa034",
    "batterydata-itech-3030mah.dtsi": "75ed493530b38b90bbf04d6dfabf0360a3cbc91b4076000e8d2c5124acc06cf9",
    "dsi-panel-boe-nt57860-2k-video.dtsi": "cd478e99d3d9d60892b52a35831eeba597d54b855717f90c9f5c73afb1c784eb",
    "dsi-panel-jdi-nt36860-2k-video.dtsi": "b281a45f4954d85e9c95385f24e921e5ea9dcc60d2b3c0665767b4b503cd34ac",
    "oculus-pacific-v1.0.dts": "09a3f3923ed1d40bb3c28f4507e22ef6b157db652b8c765114be55358eb45753",
    "oculus-pacific-v1.1.dts": "531798269fff2ddebaeb579c9b58022a443538eddad4fff42f003d6a145bfd6c",
    "oculus-pacific.dtsi": "8e0af420a16556b456be0c89798b239d223554610e385fe1f31b522796bd526d",
}


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("oculus", type=Path, help="Oculus 3.18 source directory")
    parser.add_argument("marlin", type=Path, help="Marlin 4.4 source directory")
    args = parser.parse_args()
    dest = args.marlin / DTS
    if not (dest / "msm8996.dtsi").is_file() or dest.samefile(args.oculus / DTS):
        parser.error("provide a separate donor kernel directory")
    pending = {}
    for name, expected in SOURCE_SHA256.items():
        src = args.oculus / DTS / name
        blob = src.read_bytes()
        if hashlib.sha256(blob).hexdigest() != expected:
            parser.error(f"source digest mismatch for {src}")
        out = dest / name
        if out.is_symlink() or (out.exists() and out.read_bytes() != blob):
            parser.error(f"refusing to overwrite {out}")
        if not out.exists():
            pending[out] = blob
    for out, blob in pending.items():
        with out.open("xb") as stream:
            stream.write(blob)
    print(f"Verified {len(SOURCE_SHA256)} Pacific sources, imported {len(pending)}")


if __name__ == "__main__":
    main()
