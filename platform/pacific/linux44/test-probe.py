#!/usr/bin/env python3
"""Check the actual packaged v0 boot image and run its ARM64 init with mocked syscalls."""
import argparse
import gzip
import hashlib
from pathlib import Path
import struct
import zlib

from unicorn import Uc, UC_ARCH_ARM64, UC_MODE_ARM, UC_HOOK_INTR
from unicorn.arm64_const import UC_ARM64_REG_SP, UC_ARM64_REG_X0, UC_ARM64_REG_X8
from check import require
from probe import isolated, PAGE, CMD


def parse_archive(blob):
    off, records = 0, {}
    while off < len(blob):
        require(blob[off:off+6] == b"070701", "cpio header")
        off += 6
        fields = [int(blob[i:i+8], 16) for i in range(off, off + 104, 8)]
        off += 104
        name = blob[off:off+fields[11]-1].decode()
        off = (off + fields[11] + 3) & ~3
        if name == "TRAILER!!!":
            require(not any(blob[off:]), "unexpected trailing archive")
            return records
        require(name not in records and fields[2:4] == [0, 0], "duplicate or non-root file")
        records[name] = (fields[1], fields[9], fields[10], blob[off:off + fields[6]])
        off = (off + fields[6] + 3) & ~3
    raise ValueError("missing archive trailer")


def extract_init(blob, out, framebuffer=False):
    boot = out / "arch/arm64/boot"
    ident, ksize, _, rsize, _, second, _, _, size, version, _ = struct.unpack_from("<8s10I", blob)
    require((ident, second, size, version) == (b"ANDROID!", 0, PAGE, 0), "v0 header")
    require(blob[64:576].rstrip(b"\0") == CMD, "command line")
    start = (PAGE + ksize + PAGE - 1) & -PAGE
    kernel, rd = blob[PAGE:PAGE + ksize], blob[start:start+rsize]
    require(len(blob) == start + ((rsize + PAGE - 1) & -PAGE), "image extent")
    message = kernel + struct.pack("<I", ksize) + rd + struct.pack("<II", rsize, 0)
    require(hashlib.sha1(message).digest() + bytes(12) == blob[576:608], "boot id")
    dec = zlib.decompressobj(31)
    raw = dec.decompress(kernel, 128 << 20)
    require(dec.eof and raw == (boot / "Image").read_bytes(), "kernel payload")
    dtbs = b"".join(isolated((boot / f"dts/qcom/oculus-pacific-v1.{i}.dtb").read_bytes(),
                             out / "scripts/dtc/dtc", framebuffer) for i in range(2))
    require(dec.unused_data == dtbs, "diagnostic DTBs")
    files = parse_archive(gzip.decompress(rd))
    require(set(files) == {"init", "sys", "dev", "dev/console", "dev/kmsg"}, "archive contents")
    require(files["dev/kmsg"][:3] == (0o20600, 1, 11), "kmsg device")
    require(files["dev/console"][:3] == (0o20600, 5, 1), "console device")
    require(files["init"][0] == 0o100755, "init mode")
    return files["init"][3]


def emulate(elf, pid=1, release=b"4.4.302-pacific", arch=b"aarch64", fail_restart=False):
    system = Uc(UC_ARCH_ARM64, UC_MODE_ARM)
    entry, ph = struct.unpack_from("<QQ", elf, 24)
    entsize, count = struct.unpack_from("<HH", elf, 54)
    for i in range(count):
        kind, _, off, addr, _, size, mem, _ = struct.unpack_from("<II6Q", elf, ph + i*entsize)
        if kind == 1:
            start = addr & -4096
            system.mem_map(start, ((addr + mem + 4095) & -4096) - start)
            if size:
                system.mem_write(addr, elf[off:off+size])
    system.mem_map(0x700000, 65536)
    system.reg_write(UC_ARM64_REG_SP, 0x710000)
    log, reasons = [], []

    def interrupt(cpu, interrupt_number, _):
        require(interrupt_number == 2, "unexpected interrupt")
        nr = cpu.reg_read(UC_ARM64_REG_X8)
        a, b, c, d = [cpu.reg_read(UC_ARM64_REG_X0+i) for i in range(4)]
        result = 0
        if nr == 56:
            if c == 1:
                require(cpu.mem_read(b, 10) == b"/dev/kmsg\0", "only kmsg writable")
                result = 3
            else:
                path = bytes(cpu.mem_read(b, 64)).split(b"\0")[0]
                require(c == 0 and path.startswith(b"/sys/class/graphics/fb0/"), "sysfs path")
                result = 4
        elif nr == 40:
            require(cpu.mem_read(a, 6) == b"sysfs\0" and cpu.mem_read(b, 5) == b"/sys\0"
                    and cpu.mem_read(c, 6) == b"sysfs\0" and d == 15, "mount")
        elif nr == 63:
            require(a == 4 and 8 <= c <= 80, "read")
            cpu.mem_write(b, b"test-fb\n")
            result = 8
        elif nr == 57:
            require(a == 4, "close")
        elif nr == 172:
            result = pid
        elif nr == 160:
            cpu.mem_write(a + 130, release + b"\0")
            cpu.mem_write(a + 260, arch + b"\0")
        elif nr == 64:
            require(a == 3 and c <= 100, "write")
            log.append(bytes(cpu.mem_read(b, c)))
            result = c
        elif nr == 101:
            require(struct.unpack("<QQ", cpu.mem_read(a, 16)) == (2, 0), "delay")
        elif nr == 142:
            require((a, b) == (0xfee1dead, 0x28121969), "reboot magic")
            if c == 0xa1b2c3d4:
                reasons.append(bytes(cpu.mem_read(d, 11)).split(b"\0")[0])
                if fail_restart:
                    result = -1
                else:
                    cpu.emu_stop()
            else:
                require(c == 0x1234567, "reboot command")
                reasons.append(b"fallback")
                cpu.emu_stop()
        else:
            raise ValueError(f"unexpected syscall {nr}")
        cpu.reg_write(UC_ARM64_REG_X0, result)

    system.hook_add(UC_HOOK_INTR, interrupt)
    system.emu_start(entry, 0, count=10000)
    require(log and reasons, "init did not report and restart")
    return reasons, log


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("out", type=Path)
    parser.add_argument("image", type=Path)
    parser.add_argument("--framebuffer", action="store_true")
    args = parser.parse_args()
    init = extract_init(args.image.read_bytes(), args.out, args.framebuffer)
    result, logs = emulate(init)
    require(result == [b"reboot"] and b"PID1 4.4.302-pacific aarch64 OK" in logs[0], "success case")
    require(logs.count(b"test-fb\n") == (5 if args.framebuffer else 0), "framebuffer reads")
    for wrong in (dict(pid=2), dict(release=b"3.18.31"), dict(arch=b"armv7l")):
        require(emulate(init, **wrong)[0] == [b"reboot"], "false positive")
    require(emulate(init, fail_restart=True)[0] == [b"reboot", b"fallback"], "restart fallback")
    print("v0, ramdisk, DTBs, and five emulated ARM64 PID 1 cases passed")
