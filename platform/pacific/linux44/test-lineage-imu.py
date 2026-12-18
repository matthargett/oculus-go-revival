#!/usr/bin/env python3
"""Offline opt-in checks against the two built Pacific device trees."""
import argparse
from pathlib import Path
from tempfile import TemporaryDirectory
from types import SimpleNamespace

from check import require, tree
from lineage_lab import Lineage
from probe import isolated


def guest(reader=None, calibrate=False, zygote=True):
    return Lineage(SimpleNamespace(kgsl=True, imu_reader=reader,
                                   imu_calibrate=calibrate, zygote=zygote))


def rejected(reason, *args, **kwargs):
    try:
        guest(*args, **kwargs)
    except ValueError as error:
        require(reason in str(error), f"unexpected error: {error}")
        return
    raise AssertionError("expected rejection: " + reason)


def verify(out, reader):
    default = guest()
    observe = guest(reader)
    calibrate = guest(reader, True)
    rejected("--imu-calibrate requires --imu-reader", calibrate=True)
    rejected("--imu-reader requires --zygote", reader, zygote=False)
    with TemporaryDirectory() as folder:
        copy = Path(folder) / "reader"
        blob = reader.read_bytes()
        copy.write_bytes(blob)
        pinned = guest(copy)
        copy.write_bytes(blob[:-1])
        rejected("expected the ARM64", copy)
        copy.write_bytes(blob[:-1] + bytes([blob[-1] ^ 1]))
        rejected("digest", copy)
        require(pinned.reader == blob, "reader changed after verification")

    sensors = {"/soc/spi@7579000/bmi055-gyro@2", "/soc/spi@7579000/bmi055-accel@1"}
    for path in sensors:
        require(not observe.retain(path, {"oculus,minisensor", "other"}), "loose match")
        require(not observe.retain(path + "0", {"oculus,minisensor"}), "loose path")

    for rev in (0, 1):
        dtb = (out / f"arch/arm64/boot/dts/qcom/oculus-pacific-v1.{rev}.dtb").read_bytes()
        dtc = out / "scripts/dtc/dtc"
        plain, enabled, supervised = (tree(isolated(dtb, dtc, True, g))
                                      for g in (default, observe, calibrate))
        require(supervised == enabled, "calibration altered hardware access")
        changed = {p for p in plain.keys() | enabled.keys() if plain.get(p) != enabled.get(p)}
        require(changed == (sensors if rev else set()), f"v1.{rev} changed {changed}")
        for path in changed:
            node = enabled[path]
            require(node["compatible"] == b"oculus,minisensor\0" and "status" not in node and
                    plain[path] == dict(node, status=b"disabled\0"), "unexpected change " + path)
        print(f"Pacific v1.{rev} passed, {len(changed)} BMI055 status changes")


if __name__ == "__main__":
    cli = argparse.ArgumentParser(description=__doc__)
    cli.add_argument("out", type=Path, help="Pacific kernel build directory")
    cli.add_argument("reader", type=Path, help="built Pacific IMU executable")
    args = cli.parse_args()
    verify(args.out, args.reader)
