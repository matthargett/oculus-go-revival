#!/usr/bin/env python3
"""Compare Go sensor C sources using one prepared 4.4 ARM64 build.

This compiles two isolated sets of objects with the same code generation
options. It does not compare running kernels or predict cache behavior.
"""
import argparse
from collections import Counter
from pathlib import Path
import re
import shutil
import subprocess
import tempfile

FUNCTIONS = {
    "minisensor-core": ["isr_primary", "isr_thread_fn", "spi_reg_read_locked"],
    "lis2mdl": ["isr_primary", "isr_thread_fn", "i2c_reg_read_locked"],
    "miscfifo": ["miscfifo_send_header_payload", "miscfifo_fop_read"],
}


def output(*cmd):
    return subprocess.check_output(cmd, text=True)


def build(args, root, work, driver):
    cc = args.llvm / "clang"
    headers = Path(output(cc, "-print-resource-dir").strip()) / "include"
    arch = Path("arch/arm64/include")
    # Overlay just these private headers, never the 3.18 kernel interfaces.
    for header in ("linux/miscfifo.h", "linux/oculus/minisensor.h",
                   "uapi/linux/oculus/minisensor.h", "uapi/linux/oculus/lis2mdl.h"):
        dest = work / header
        dest.parent.mkdir(parents=True, exist_ok=True)
        shutil.copyfile(root / "include" / header, dest)
    include = [work, args.tree / arch, args.out / arch / "generated/uapi",
               args.out / arch / "generated", args.tree / "include", args.out / "include",
               args.tree / arch / "uapi", args.tree / "include/uapi",
               args.out / "include/generated/uapi"]
    src = root / "drivers/staging/oculus" / (driver + ".c")
    obj = work / (driver + ".o")
    name = driver.replace("-", "_")
    subprocess.run([cc, "-nostdinc", "-isystem", headers,
                    *["-I" + str(p) for p in include],
                    "-include", args.tree / "include/linux/kconfig.h",
                    "-D__KERNEL__", "-DKBUILD_STR(s)=#s",
                    f"-DKBUILD_BASENAME=KBUILD_STR({name})",
                    f"-DKBUILD_MODNAME=KBUILD_STR({name})",
                    "--target=aarch64-linux-gnu", "-mlittle-endian", "-std=gnu89",
                    "-Os", "-fno-strict-aliasing", "-fno-common", "-fno-PIE",
                    "-mno-implicit-float", "-DCONFIG_AS_LSE=1", "-fno-pic",
                    "-fno-asynchronous-unwind-tables", "-fno-delete-null-pointer-checks",
                    "-DCC_HAVE_ASM_GOTO", "-fstack-protector-strong", "-mno-global-merge",
                    "-fno-omit-frame-pointer", "-fno-optimize-sibling-calls",
                    "-fno-strict-overflow", "-fno-merge-all-constants", "-fno-stack-check",
                    "-fno-function-sections", "-fno-data-sections",
                    "-Wno-default-const-init-field-unsafe", "-Wno-asm-operand-widths",
                    "-Wno-gnu-variable-sized-type-not-at-end",
                    "-Wno-address-of-packed-member", "-Wno-unknown-warning-option",
                    "-c", src, "-o", obj], check=True)
    return obj


def inspect(llvm, path, function):
    disasm = output(llvm / "llvm-objdump", "-dr", "--disassemble-symbols=" + function, path)
    words = re.findall(r"^\s*[0-9a-f]+:\s+([0-9a-f]{8})\s+", disasm, re.M)
    if not words:
        raise ValueError(f"no AArch64 instructions for {path}:{function}")
    targets = re.findall(r"R_AARCH64_(?:CALL|JUMP)26\s+(\S+)", disasm)
    # Local direct calls have no relocation. A relocation placeholder points
    # to the current instruction, labelled as the containing symbol + offset.
    targets.extend(t for t in re.findall(r"\bbl\s+0x[0-9a-f]+ <([^>]+)>", disasm)
                   if t.split("+")[0] != function)
    indirect = len(re.findall(r"\b(?:blr|br)\s+x\d+", disasm))
    return words, Counter(targets), indirect


def main(args):
    version = output(args.llvm / "clang", "--version").splitlines()[0]
    print(version + "\nARM64 -Os, shared 4.4 headers, static bytes before link")
    total = [0, 0]
    with tempfile.TemporaryDirectory() as tmp:
        for driver, functions in FUNCTIONS.items():
            objects = [build(args, root, Path(tmp) / str(i), driver)
                       for i, root in enumerate((args.stock, args.tree))]
            sizes = [int(re.search(r"^\.text\s+(\d+)", output(args.llvm / "llvm-size", "-A", obj),
                                   re.M).group(1)) for obj in objects]
            total = [a + b for a, b in zip(total, sizes)]
            print(f"{driver} .text {sizes[0]} -> {sizes[1]}")
            for name in functions:
                old, new = [inspect(args.llvm, obj, name) for obj in objects]
                print(f"  {name} {len(old[0])*4} -> {len(new[0])*4}, "
                      f"same opcodes {old[0] == new[0]}, indirect sites {old[2]} -> {new[2]}")
                print("    direct targets", dict(new[1]))
                if old[1] != new[1]:
                    print("    added", dict(new[1] - old[1]), "removed", dict(old[1] - new[1]))
                if name == "isr_primary" and old != new:
                    raise ValueError("primary IRQ code or target changed")
    print(f"Combined .text {total[0]} -> {total[1]} bytes")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    for key in ("stock", "tree", "out", "llvm"):
        parser.add_argument(key, type=Path)
    main(parser.parse_args())
