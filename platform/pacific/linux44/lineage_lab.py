#!/usr/bin/env python3
"""Repack the verified Sailfish recovery userspace for a temporary Pacific boot."""
import argparse
import base64
import hashlib
import lzma
import os
from pathlib import Path
import re
import stat
import struct
import subprocess
import tempfile

from probe import CMD, build, require

HERE = Path(__file__).resolve().parent
BOOT = "2cdadceebd69b1e5048b162c8115ee36e97abb005575893c8051ef49be9ece16"
USB = {
    "/soc/ssusb@6a00000": "qcom,dwc-usb3-msm",
    "/soc/ssusb@6a00000/dwc3@6a00000": "snps,dwc3",
    "/soc/qusb@7411000": "qcom,qusb2phy",
    "/soc/ssphy@7410000": "qcom,usb-ssphy-qmp-v2",
    "/soc/dbm@6af8000": "qcom,usb-dbm-1p5",
}
PROGRAMS = {"sh", "linker64", "init", "adbd", "servicemanager", "toolbox", "toybox"}


def entries(boot):
    require(boot.stat().st_size == 29966336, "wrong donor size")
    image = boot.read_bytes()
    require(hashlib.sha256(image).hexdigest() == BOOT, "wrong donor SHA256")
    kernel, _, size = struct.unpack_from("<III", image, 8)
    start = 4096 + ((kernel+4095) & ~4095)
    data = lzma.decompress(image[start:start+size])
    pos = 0
    while True:
        require(data[pos:pos+6] == b"070701", "bad newc")
        meta = [int(data[pos+6+i*8:pos+14+i*8], 16) for i in range(13)]
        name = data[pos+110:pos+109+meta[11]].decode()
        if name == "TRAILER!!!":
            return
        require(not name.startswith("/") and ".." not in Path(name).parts and
                re.fullmatch(r"[a-zA-Z0-9._/@+=\[\]-]+", name), "unexpected path " + name)
        pos = (pos+110+meta[11]+3) & ~3
        yield name, meta[1], meta[2], meta[3], data[pos:pos+meta[6]]
        pos = (pos+meta[6]+3) & ~3


def public_key(path):
    key = path.read_bytes().split()[0]
    require(len(base64.b64decode(key, validate=True)) == 524, "expected adbkey.pub")
    return key + b" pacific-lab\n"


class Lineage:
    pacific_usb = True
    cmdline = CMD.replace(b"rdinit=/init", b"rdinit=/guard androidboot.selinux=permissive")

    def __init__(self, args):
        self.args = args

    def retain(self, path, matches):
        return path in USB and matches == {USB[path]}

    def ramdisk(self, out, cc):
        with tempfile.TemporaryDirectory() as folder:
            root = Path(folder)
            spec = []
            def add(path, data, mode, uid=0, gid=0):
                filename = 'entry%d' % len(spec)
                (root/filename).write_bytes(data)
                # gen_init_cpio -t covers synthetic entries. For regular files
                # the tool uses the input mtime. Normalize only our new copy.
                os.utime(root/filename, (0, 0))
                spec.append(f"file /{path} {filename} {mode:04o} {uid} {gid}")

            for name, mode, uid, gid, data in entries(self.args.donor):
                if name.startswith(("res/", "first_stage_ramdisk/", "vendor/", "odm/")):
                    continue
                if stat.S_ISDIR(mode):
                    spec.append(f"dir /{name} {mode & 0o777:04o} {uid} {gid}")
                elif stat.S_ISLNK(mode):
                    target = data.decode()
                    if name.startswith("system/bin/") and target not in PROGRAMS:
                        continue
                    spec.append(f"slink /{name} {target} 0777 {uid} {gid}")
                elif stat.S_ISREG(mode):
                    if name == "system/bin/recovery":
                        # IsRecoveryMode() looks for this path. Don't run an installer.
                        add(name, b"recovery marker\n", 0o444)
                    elif name.startswith("system/bin/") and name[11:] in PROGRAMS:
                        add(name, data, 0o755)
                    elif name == "system/etc/init/hw/init.rc":
                        add(name, (HERE/'lineage.rc').read_bytes(), 0o644)
                    elif (name.startswith("system/lib64/") or name in (
                            "system/etc/cgroups.json", "system/etc/ld.config.txt",
                            "system/etc/ramdisk/build.prop", "system/etc/ueventd.rc",
                            "system/etc/mkshrc", "system/etc/init/servicemanager.recovery.rc",
                            "prop.default", "sepolicy") or name.endswith("_contexts")):
                        add(name, data, 0o644)
            spec.append("nod /dev/kmsg 0600 0 0 c 1 11")
            add("adb_keys", public_key(self.args.pubkey), 0o644)
            subprocess.run([cc, "-Os", "-ffreestanding", "-fno-stack-protector",
                            "-nostdlib", "-static", "-Wl,-e,_start", "-Wl,--build-id=none",
                            "-Werror", "-Wall", "-Wextra", f"-DLINEAGE_SECONDS={self.args.hold}",
                            HERE/"init-probe.c", "-o", root/"guard"], check=True)
            add("guard", (root/"guard").read_bytes(), 0o755)
            (root/"spec").write_text("\n".join(spec)+"\n")
            cpio = subprocess.check_output([out/"usr/gen_init_cpio", "-t", "0", "spec"], cwd=root)
            require(len(cpio) < 48*1024*1024, "oversize recovery")
            return lzma.compress(cpio, check=lzma.CHECK_CRC32, preset=1)


if __name__ == "__main__":
    cli = argparse.ArgumentParser(description=__doc__)
    for field in ("out", "cc", "backup", "donor", "pubkey", "dest"):
        cli.add_argument(field, type=Path)
    cli.add_argument("--hold", type=int, default=40, choices=range(20, 181, 2))
    args = cli.parse_args()
    os.umask(0o077)
    build(args.out.resolve(), args.cc.absolute(), args.backup, args.dest, False, Lineage(args))
