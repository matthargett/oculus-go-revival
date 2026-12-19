#!/usr/bin/env python3
"""Build an optional one-shot hardware diagnostic. Never flash the resulting image."""
import argparse
import gzip
import os
from pathlib import Path
import struct
import subprocess
import tempfile

from probe import build, require
from optics import vertices
import native_lab

HERE = Path(__file__).resolve().parent


class Lab:
    def __init__(self, args):
        self.args = args

    def retain(self, path, matches):
        if (getattr(self.args, "adsp", None) and path == "/soc/qcom,lpass@9300000"
                and matches == {"qcom,pil-tz-generic"}):
            return True
        if self.args.venus and path == "/soc/qcom,venus@ce0000" and matches == {"qcom,pil-tz-generic"}:
            return True
        if self.args.imu and matches <= {"oculus,minisensor", "oculus,lis2mdl"}:
            return True
        return bool(self.args.kgsl and (
            (path == "/soc/qcom,kgsl-3d0@b00000" and matches == {"qcom,kgsl-3d0"}) or
            (path == "/soc/qcom,kgsl-hyp" and matches == {"qcom,pil-tz-generic"})))

    def ramdisk(self, out, cc):
        with tempfile.TemporaryDirectory() as folder:
            root = Path(folder)
            cmd = [cc, "-std=gnu11", "-static", "-O2", "-mcpu=kryo", "-Wall", "-Wextra",
                   "-Werror", "-Wl,-s", "-Wl,--build-id=none", "-iquote",
                   self.args.src / "include/uapi/linux",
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
            files = {}
            if self.args.adsp:
                import adsp_lab
                config = (out / ".config").read_text().splitlines()
                require("CONFIG_MSM_ADSP_LOADER=y" in config and "CONFIG_HTC_AUDIO_DEBUG=y" not in config,
                        "unexpected ADSP loader configuration")
                spec += adsp_lab.stage(self.args.adsp, root)
                cmd.append("-DLAB_ADSP")
            if self.args.android_abi:
                cmd.append("-DLAB_ANDROID")
            if self.args.venus:
                cmd.append("-DLAB_VENUS")
                if self.args.decode_frame:
                    cmd.append("-DLAB_VENUS_FRAME")
                for name in ("venus.mdt","venus.b00","venus.b01","venus.b02","venus.b03","venus.b04"):
                    files[name] = self.args.venus / name
            if self.args.native:
                spec += native_lab.stage(self.args.native, root)
                cmd.append("-DLAB_NATIVE")
            if not self.args.no_display:
                cmd.append("-DLAB_DISPLAY")
            if self.args.mesh:
                (root / "optics").write_bytes(vertices(self.args.mesh.read_bytes()))
                spec += "file /optics optics 0400 0 0\n"
                cmd.append("-DLAB_MESH")
            if self.args.imu:
                cmd += ["-DLAB_IMU", "-iquote", self.args.src / "include/uapi/linux/oculus"]
            if self.args.kgsl:
                cmd.append("-DLAB_KGSL")
                for name in ("a530_pm4.fw", "a530_pfp.fw", "a530v3_gpmu.fw2", "a530v3_seq.fw2",
                             "a530_zap.mdt", "a530_zap.b00", "a530_zap.b01", "a530_zap.b02"):
                    files[name] = self.args.kgsl / name
            if self.args.bt:
                config = (out/".config").read_text().splitlines()
                for setting in ("BT", "BT_BREDR", "BT_HCIUART", "BT_HCIUART_H4"):
                    require(f"CONFIG_{setting}=y" in config, f"missing built-in {setting}")
                cmd += ["-DLAB_BT", "-DPACIFIC_BT_MGMT=1"]
                if self.args.bt_host:
                    host = self.args.bt_host.read_bytes()
                    require(len(host) == 6 and host not in (bytes(6), b"\xff" * 6), "invalid adapter")
                    (root/"bt-host").write_bytes(host)
                    spec += "file /bt-host bt-host 0400 0 0\n"
                    cmd.append("-DPACIFIC_BT_LOCAL=1")
                if self.args.pair:
                    peer = self.args.pair.read_bytes()
                    require(len(peer) == 6 and peer not in (host, bytes(6), b"\xff" * 6),
                            "invalid DualSense address")
                    (root / "bt-peer").write_bytes(peer)
                    spec += "file /bt-peer bt-peer 0400 0 0\n"
                    inputs = HERE.parents[2] / "input"
                    cmd += ["-DPACIFIC_HID=1", "-DPACIFIC_BT_WATCH=1", "-I", inputs, inputs/"pad.c", inputs/"gamepad.c"]
                if self.args.fast:
                    cmd.append("-DPACIFIC_BT_FAST=1")
                for version in ("3.2", "3.0"):
                    for name in (f"rampatch_tlv_{version}.tlv", f"nvm_tlv_{version}.bin"):
                        files[name] = self.args.bt / name
            if files:
                spec += "dir /lib 0755 0 0\ndir /lib/firmware 0755 0 0\n"
                for name, path in files.items():
                    require(path.is_file() and 0 < path.stat().st_size < (1024 if self.args.venus else 256) * 1024,
                            f"missing or oversized private firmware {name}")
                    (root/name).write_bytes(path.read_bytes())
                    spec += f"file /lib/firmware/{name} {name} 0400 0 0\n"
            subprocess.run([cc, "-Os", "-ffreestanding", "-fno-stack-protector",
                            "-nostdlib", "-static", "-Wl,-e,_start", "-Wl,--build-id=none",
                            "-Werror", "-Wall", "-Wextra", "-DLAB_SECONDS=115" if self.args.pair else "-DLAB_SECONDS=95",
                            HERE / "init-probe.c", "-o", root / "init"], check=True)
            subprocess.run(cmd + ["-Wl,--wrap=arc4random_buf,--wrap=arc4random,--wrap=arc4random_uniform",
                                  HERE / "lab-random.c", HERE / "init-lab.c",
                                  *(["-lz", "-lm"] if self.args.pair else []), "-o", root / "lab"], check=True)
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
            limit = native_lab.MAX_RAW if self.args.native else (12 if self.args.adsp else 2)*1024*1024
            require(len(cpio) < limit and elf in cpio and b"TRAILER!!!" in cpio,
                    "bad or oversized cpio")
            packed = gzip.compress(cpio, mtime=0)
            if self.args.native and len(packed) > native_lab.MAX_PACKED:
                # The complete Dawn GLES worker and both GL stacks exceed
                # the gzip budget. Keep the same physical placement checks.
                import lzma
                require("CONFIG_RD_XZ=y" in (out / ".config").read_text().splitlines(),
                        "native payload needs an XZ-capable kernel")
                packed = lzma.compress(cpio, format=lzma.FORMAT_XZ,
                                       check=lzma.CHECK_CRC32, preset=1)
            return packed


if __name__ == "__main__":
    cli = argparse.ArgumentParser(description=__doc__)
    for field in ("out", "src", "cc", "backup", "dest"):
        cli.add_argument(field, type=Path)
    cli.add_argument("--hold", type=int, choices=range(0, 16), default=1,
                     help="extra seconds per refresh rate")
    cli.add_argument("--adsp", type=Path, help="private Go vendor firmware directory for isolated LPASS")
    cli.add_argument("--android-abi", action="store_true", help="test Binder, shared memory and a BPF array")
    cli.add_argument("--decode-frame", action="store_true", help="verify HEVC and AVC NV12 frames")
    cli.add_argument("--venus", type=Path, help="private directory with Go Venus firmware")
    cli.add_argument("--native", type=Path, help="private standalone ARM64 bionic test directory")
    cli.add_argument("--mesh", type=Path, help="local Pacific v6 distortion-mesh.bin")
    cli.add_argument("--kgsl", type=Path, help="private directory of original A530 firmware")
    cli.add_argument("--no-display", action="store_true", help="leave panel drivers disabled")
    cli.add_argument("--imu", action="store_true", help="sample the EVT IMU and magnetometer")
    cli.add_argument("--bt", type=Path, help="private directory containing Rome firmware")
    cli.add_argument("--fast", action="store_true", help="check 3 Mbaud UART")
    cli.add_argument("--bt-host", type=Path, help="original Go adapter address, six private HCI bytes")
    cli.add_argument("--pair", type=Path, help="pinned DualSense address, six private HCI bytes")
    args = cli.parse_args()
    require(not args.adsp or (args.no_display and not any((args.kgsl, args.venus, args.imu, args.bt, args.android_abi))),
            "--adsp requires --no-display with no other workers")
    require(not args.android_abi or (args.no_display and not any((args.kgsl, args.venus, args.imu, args.bt))),
            "--android-abi requires --no-display with no other workers")
    require(not args.decode_frame or args.venus, "--decode-frame requires --venus")
    require(not args.venus or (args.no_display and not args.kgsl and not args.imu and not args.bt),
            "--venus requires --no-display with no other workers")
    require(not args.native or (args.no_display and args.kgsl and not args.imu and not args.bt),
            "--native requires --kgsl and --no-display only")
    require(not args.mesh or not args.no_display, "--mesh needs display")
    require(not args.pair or (args.bt and args.bt_host and args.fast and args.no_display
                              and not args.kgsl and not args.imu),
            "--pair needs --bt, --bt-host, --fast and --no-display with no other probes")
    require(not args.bt_host or args.bt, "adapter needs bt")
    require(not args.fast or args.bt, "fast needs bt")
    require(not args.no_display or args.kgsl or args.imu or args.bt or args.venus or args.android_abi or args.adsp,
            "no active test")
    # RAM disks can contain adapter and peer identities and private firmware.
    os.umask(0o077)
    build(args.out.resolve(), args.cc.absolute(), args.backup, args.dest, not args.no_display, Lab(args))
