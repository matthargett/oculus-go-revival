#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""Reproduce Kbuild's final arm64 thin-archive link and optionally add the AVCS check."""
import argparse
import gzip
import hashlib
from pathlib import Path
import shlex
import subprocess

HERE = Path(__file__).resolve().parent


def check(result, message):
    if not result:
        raise SystemExit(message)


def flags(out, cmd):
    # Read only trusted local Kbuild flags. Do not run the recorded shell
    # command or reuse its output and dependency file names.
    line = (out / cmd).read_text().splitlines()[0].split(" := ", 1)[1]
    args = shlex.split(line.replace("$(pound)", "#"))
    check(args[0] == "clang" and args[1].startswith("-Wp,-MD,") and
          args[-4:-2] == ["-c", "-o"], cmd)
    selected = args[2:-4]
    check(not any(x.startswith(("-Wp,", "-M", "-o")) for x in selected), cmd)
    return [s.replace("adsp_loader", "pacific_avcs") for s in selected]


def run(out, cc, dest, extra):
    tools = cc.absolute().parent
    dest = dest.resolve()
    check(not dest.is_relative_to(out), "keep diagnostics outside the kernel build")
    dest.mkdir()
    path = dest / "vmlinux"
    arch = dest / "arch/arm64/boot"
    arch.mkdir(parents=True)
    extra_obj = []

    def tool(name, *opts, data=None):
        return subprocess.check_output([tools / name, *opts], input=data, cwd=out)

    def link(*objs):
        tool("ld.lld", "-EL", "-maarch64elf", "--no-undefined", "-X", "-z", "norelro",
             "--fix-cortex-a53-843419", "--build-id", "-o", path, "-T",
             "arch/arm64/kernel/vmlinux.lds", "--whole-archive", "built-in.o",
             "--no-whole-archive", *extra_obj, "--start-group", "arch/arm64/lib/lib.a",
             "lib/lib.a", "--end-group", *objs)

    if extra:
        obj = dest / "pacific-avcs.o"
        cflags = flags(out, "drivers/soc/qcom/qdsp6v2/.adsp-loader.o.cmd")
        tool("clang", *cflags, "-c", "-o", obj, HERE / "pacific-avcs.c")
        extra_obj.append(obj)

    # Follow scripts/link-vmlinux.sh. The object files in the existing
    # built-in.o archive remain under their original, read-only paths.
    asm = flags(out, "arch/arm64/kernel/.head.o.cmd")
    link()
    prev = tool("llvm-nm", "-n", path)
    for i in range(1, 5):
        obj = dest / f"kallsyms{i}.o"
        listing = subprocess.check_output([out / "scripts/kallsyms", "--all-symbols"],
                                          input=prev, cwd=out)
        tool("clang", *asm, "-c", "-o", obj, "-x", "assembler-with-cpp", "-", data=listing)
        link(obj)
        current = tool("llvm-nm", "-n", path)
        if current == prev:
            break
        prev = current
    else:
        raise SystemExit("kallsyms failed to converge")
    print("converged in", i, "kallsyms passes")
    subprocess.run([out / "scripts/sortextable", path], check=True)
    tool("llvm-objcopy", "-O", "binary", "-R", ".note", "-R", ".note.gnu.build-id",
         "-R", ".comment", "-S", path, arch / "Image")
    b = (arch / "Image").read_bytes()
    print(len(b), hashlib.sha256(b).hexdigest())
    if not extra:
        check(b == (out / "arch/arm64/boot/Image").read_bytes(), "baseline mismatch")
        print("baseline bit-exact")
        return
    for sub in ["usr", "scripts", ".config", "arch/arm64/boot/dts"]:
        (dest / sub).symlink_to(out / sub)
    blob = gzip.compress(b, mtime=0)
    (arch / "Image.gz").write_bytes(blob)
    for v in range(2):
        blob += (arch / f"dts/qcom/oculus-pacific-v1.{v}.dtb").read_bytes()
    (arch / "Image.gz-dtb").write_bytes(blob)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("out", type=Path)
    parser.add_argument("cc", type=Path)
    parser.add_argument("dest", type=Path)
    parser.add_argument("--extra", action="store_true")
    a = parser.parse_args()
    run(a.out.resolve(), a.cc, a.dest, a.extra)
