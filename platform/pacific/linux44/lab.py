#!/usr/bin/env python3
"""Build an optional one-shot hardware diagnostic. Never flash the resulting image."""
import argparse
import gzip
from pathlib import Path
import struct
import subprocess
import tempfile

from probe import build, require

HERE = Path(__file__).resolve().parent


class Lab:
    def __init__(self, args):
        self.args = args

    def ramdisk(self, out, cc):
        with tempfile.TemporaryDirectory() as folder:
            root = Path(folder)
            cmd = [cc, "-std=gnu11", "-static", "-O2", "-mcpu=kryo", "-Wall", "-Wextra",
                   "-Werror", "-Wl,-s", "-Wl,--build-id=none", "-iquote",
                   self.args.src / "include/uapi/linux", "-DLAB_DISPLAY",
                   f"-DLAB_HOLD={self.args.hold}"]
            spec = """dir /sys 0755 0 0
dir /proc 0755 0 0
dir /dev 0755 0 0
nod /dev/console 0600 0 0 c 5 1
nod /dev/kmsg 0600 0 0 c 1 11
nod /dev/null 0666 0 0 c 1 3
nod /dev/urandom 0444 0 0 c 1 9
nod /dev/fb0 0600 0 0 c 29 0
file /init init 0755 0 0
file /lab lab 0755 0 0
"""
            subprocess.run([cc, "-Os", "-ffreestanding", "-fno-stack-protector",
                            "-nostdlib", "-static", "-Wl,-e,_start", "-Wl,--build-id=none",
                            "-Werror", "-Wall", "-Wextra", "-DLAB_SECONDS=60",
                            HERE / "init-probe.c", "-o", root / "init"], check=True)
            subprocess.run(cmd + ["-Wl,--wrap=arc4random_buf,--wrap=arc4random,--wrap=arc4random_uniform",
                                  HERE / "lab-random.c", HERE / "init-lab.c", "-o", root / "lab"], check=True)
            elf = (root / "lab").read_bytes()
            require(elf[:6] == b"\x7fELF\x02\x01" and elf[16:20] == b"\x02\x00\xb7\x00",
                    "ARM64 executable required")
            phoff, = struct.unpack_from("<Q", elf, 32)
            step, n = struct.unpack_from("<HH", elf, 54)
            for i in range(n):
                kind, = struct.unpack_from("<I", elf, phoff+i*step)
                require(kind not in (2, 3), "init must be static")
            (root/"spec").write_text(spec)
            cpio = subprocess.check_output([out/"usr/gen_init_cpio", "-t", "0", "spec"], cwd=root)
            require(len(cpio)<2*1024*1024 and elf in cpio and b"TRAILER!!!" in cpio,
                    "bad or oversized cpio")
            return gzip.compress(cpio, mtime=0)


if __name__ == "__main__":
    cli = argparse.ArgumentParser(description=__doc__)
    for field in ("out", "src", "cc", "backup", "dest"):
        cli.add_argument(field, type=Path)
    cli.add_argument("--hold", type=int, choices=range(0, 16), default=1,
                     help="extra seconds per refresh rate")
    args = cli.parse_args()
    build(args.out.resolve(), args.cc.absolute(), args.backup, args.dest, True, Lab(args))
