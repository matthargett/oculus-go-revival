#!/usr/bin/env python3
"""Apply the Pacific source series in a fresh directory. No network or device access."""
import argparse
from hashlib import sha256
import os
from pathlib import Path
import subprocess
import sys
from tempfile import TemporaryDirectory

HERE = Path(__file__).resolve().parent
GO = "9cab051b428f833c0bc5ee493c1026a93bd8b2c91472e295ba7d9efb1d123846"
DONOR = "d5a50491d21cc4922ca10013a81d56b5a71e7ce6a58435fe8f36f8ea0454bd14"
SERIES = [
    "pacific-board.patch",
    "import-dts.py",
    "pacific-dts.patch",
    "pacific-thermal.patch",
    "ramoops-memory-region.patch",
    "ramoops-dt-size.patch",
    "import-sensors.py",
    "sensors.patch",
    "pacific-panel.patch",
    "pacific-panel-power.patch",
    "pacific-usb-power.patch",
    "pacific-charge-stage.patch",
    "pacific-rails.patch",
    "pacific-usb.patch",
    "pacific-charge-fault.patch",
    "pacific-layer-color.patch",
    "pacific-present.patch",
    "pacific-split-probe.patch",
    "pacific-dsi-link-ready.patch",
    "pacific-fixed-lvs.patch",
    "pacific-hci-uart.patch",
    "pacific-watchdog.patch",
]


def verify(path, expected):
    h = sha256()
    with path.open("rb") as stream:
        for data in iter(lambda: stream.read(1 << 20), b""):
            h.update(data)
    if h.hexdigest() != expected:
        raise ValueError(f"archive digest mismatch for {path}")


def extract(path, dest):
    dest.mkdir()
    subprocess.run(["tar", "-xzf", path, "-C", dest, "--strip-components=1"], check=True)


def prepare(oculus, donor, target, *, warp_deadlines=False, warp_share=False):
    if os.path.lexists(target):
        raise FileExistsError(f"refusing to replace {target}")
    verify(oculus, GO)
    verify(donor, DONOR)
    with TemporaryDirectory(prefix=".pacific-", dir=target.parent) as folder:
        stock, kernel = Path(folder) / "oculus", Path(folder) / "kernel"
        extract(oculus, stock)
        extract(donor, kernel)
        if (kernel / "makefile").exists():
            raise ValueError("a case-sensitive filesystem is required")
        series = SERIES + (["warp-deadline.patch"] if warp_deadlines or warp_share else [])
        if warp_share:
            series.append("warp-share.patch")
        for step in series:
            if step.endswith(".py"):
                subprocess.run([sys.executable, HERE / step, stock, kernel], check=True)
            else:
                with (HERE / step).open("rb") as delta:
                    subprocess.run(["patch", "-p1", "-f", "-F0"], cwd=kernel,
                                   stdin=delta, check=True)
        subprocess.run([sys.executable, HERE / "generate-config.py", kernel], check=True)
        kernel.rename(target)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("oculus", type=Path)
    parser.add_argument("donor", type=Path)
    parser.add_argument("target", type=Path)
    parser.add_argument("--warp-deadlines", action="store_true",
                        help="add the experimental Adreno warp deadline input")
    parser.add_argument("--warp-share", action="store_true",
                        help="budget a share of each scan for timewarp under high GPU load")
    args = parser.parse_args()
    try:
        prepare(args.oculus, args.donor, args.target,
                warp_deadlines=args.warp_deadlines, warp_share=args.warp_share)
    except (OSError, ValueError, subprocess.CalledProcessError) as exc:
        parser.error(str(exc))
