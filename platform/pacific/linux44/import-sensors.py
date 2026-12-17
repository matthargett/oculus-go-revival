#!/usr/bin/env python3
"""Copy the unmodified Oculus Go sensor sources into a Linux 4.4 source tree.

Run before applying sensors.patch. Both arguments are kernel source roots.
"""
import argparse
import hashlib
from pathlib import Path

# Oculus Go 9475755c1a328a7b873721897ef339a8ad35c86a
FILES = {
    "drivers/staging/oculus/Kconfig": "f0e64dc10157804928dce9da577eab592a65cb849fe97a01999c5ce844ef28c9",
    "drivers/staging/oculus/Makefile": "41e259773661c9cd79c731ee0a5fa305be931165cb6ca3edaadb8ffc5339c688",
    "drivers/staging/oculus/lis2mdl.c": "57c97589187c856fb207df5af3031fa7f361fe351f9ab5fc00c1471fafe73818",
    "drivers/staging/oculus/minisensor-core.c": "a9b2f75d01afc9d2d6a1f5e9a057be6c3aaac428140ab8fd93e0a398b2fdac9a",
    "drivers/staging/oculus/miscfifo-sample.c": "82aaf4d1cdc257e383ccde0960e477e474cf6a1dd50d4f0b3b2c100a49424c7a",
    "drivers/staging/oculus/miscfifo.c": "3ad21a63cff46445a1f72a338d9b1221e02fc05036922f52858af3a3590ca22d",
    "include/linux/miscfifo.h": "86684bdfe72ec179d5e6282f00a720466b447811073ef009adfb951de6d1753b",
    "include/linux/oculus/minisensor.h": "7916d4c7c73ae50e3663137e012d1819e2dd08ed49fed67056f498a79024b258",
    "include/uapi/linux/oculus/lis2mdl.h": "d0ce19150a6502808f76ec507f708ef20299be87019392e992fb0e78c6cb4fd2",
    "include/uapi/linux/oculus/minisensor.h": "d2078a010d17913db558c38e4e61c43e6e7307ae406036b6a7fedc4ba072e0b2",
}


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("oculus", type=Path)
    parser.add_argument("destination", type=Path)
    args = parser.parse_args()
    if not (args.destination / "drivers/staging/Kconfig").is_file():
        parser.error("destination must be the Linux 4.4 source tree")

    pending = {}
    for name, digest in FILES.items():
        data = (args.oculus / name).read_bytes()
        if hashlib.sha256(data).hexdigest() != digest:
            parser.error(f"unexpected Oculus source revision for {name}")
        target = args.destination / name
        if target.is_file() and target.read_bytes() == data:
            continue
        if target.exists() or target.is_symlink():
            parser.error(f"would overwrite {target}")
        pending[target] = data

    for target, data in pending.items():
        target.parent.mkdir(parents=True, exist_ok=True)
        target.write_bytes(data)


if __name__ == "__main__":
    main()
