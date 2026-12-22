#!/usr/bin/env python3
"""Compare Go and donor graphics UAPI headers with Android NDK Clang.

This reports layout and ioctl encodings, not driver behavior, kernel compat
handlers, or the meaning of flags, unions and previously reserved fields.
Run: python3 audit-pacific-uapi.py GO_TREE DONOR_TREE NDK_TOOLCHAIN/bin/clang
"""
import argparse
import re
import shutil
import subprocess
import tempfile
from pathlib import Path

SOURCE = """#include <stddef.h>
#include <stdint.h>
#include <sys/ioctl.h>
#define __user
#include <linux/msm_mdp_ext.h>
#include <linux/msm_kgsl.h>
#include <linux/msm_ion.h>
"""
FAMILIES = ("MSMFB_", "IOCTL_KGSL_", "ION_IOC_")
LAYOUT = re.compile(
    r"^\s*0 \| struct ((?:mdp|msmfb|kgsl|ion|msm_ion|mdss)_\w+)\n"
    r"((?:[^\n]+\n)+?)\s+\| \[sizeof=(\d+), align=(\d+)\]", re.M)
DIRECT_MEMBER = re.compile(r"^\s*(\d+) \|   \S.*?\s(\w+)\s*$", re.M)


def stage(tree, root):
    # Keep the NDK's general userspace headers. Overlay only vendor UAPIs,
    # including the indirection that 3.18 uses for staging ION headers.
    dest = root / "linux"
    dest.mkdir(parents=True)
    for name in ("msm_mdp.h", "msm_mdp_ext.h", "msm_kgsl.h", "msm_ion.h", "ion.h"):
        shutil.copyfile(tree / "include/uapi/linux" / name, dest / name)
    for name in ("msm_ion.h", "ion.h"):
        path = tree / "drivers/staging/android/uapi" / name
        if path.is_file():
            nested = dest / "staging/android/uapi"
            nested.mkdir(parents=True, exist_ok=True)
            shutil.copyfile(path, nested / name)


def inspect(root, arch, clang):
    command = [clang, f"--target={arch}-linux-android24", "-I", str(root), "-x", "c", "-"]

    def run(source, *args):
        return subprocess.run(command + list(args), input=source, stdout=subprocess.PIPE,
                              check=True, text=True).stdout

    layouts = run(SOURCE, "-Xclang", "-fdump-record-layouts-complete", "-fsyntax-only")
    structs = {}
    for name, body, size, align in LAYOUT.findall(layouts):
        fields = {key: int(offset) for offset, key in DIRECT_MEMBER.findall(body)}
        structs[name] = (int(size), int(align), fields)

    defines = run(SOURCE, "-dM", "-E")
    names = re.findall(r"^#define (\w+)\s+_IO[WR]*\(", defines, re.M)
    ioctls = [name for name in names if name.startswith(FAMILIES)]
    source = SOURCE + "".join(f"unsigned int audit_{key} = {key};\n" for key in ioctls)
    ir = run(source, "-emit-llvm", "-S", "-o", "-")
    constants = re.findall(r"^@audit_(\w+) = .*?i32 ([-0-9]+),", ir, re.M)
    encoded = {key: int(value) & 0xffffffff for key, value in constants}
    if set(encoded) != set(ioctls) or not structs or not all(
            any(k.startswith(f) for k in encoded) for f in FAMILIES):
        raise RuntimeError("Incomplete Clang record or ioctl output")
    return structs, encoded


def compare(arch, original, replacement):
    go, old = original
    donor, new = replacement
    mismatches = sorted(k for k in old if old[k] != new.get(k))
    counts = ", ".join(f"{sum(k.startswith(f) for k in old)} {f[:-1]}" for f in FAMILIES)
    print(f"{arch}: {len(old) - len(mismatches)}/{len(old)} original ioctl encodings match "
          f"({counts}), {len(go)} original named structs examined")
    for name in mismatches:
        value = hex(new[name]) if name in new else "missing"
        print(f"  ioctl {name} {hex(old[name])} -> {value}")
    for name in sorted(go):
        if name not in donor:
            print(f"  missing struct {name}")
            continue
        a, b = go[name], donor[name]
        if a[:2] != b[:2]:
            print(f"  size/alignment {name} {a[:2]} -> {b[:2]}")
        for member, offset in a[2].items():
            after = b[2].get(member)
            if offset != after:
                print(f"  offset {name}.{member} {offset} -> {after}")
    return bool(mismatches)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("go", type=Path)
    parser.add_argument("donor", type=Path)
    parser.add_argument("clang", help="Path to Android NDK clang")
    args = parser.parse_args()
    with tempfile.TemporaryDirectory() as tmp:
        roots = [Path(tmp) / "go", Path(tmp) / "donor"]
        for tree, root in zip([args.go, args.donor], roots):
            stage(tree, root)
        failed = False
        for arch in ("aarch64", "armv7a"):
            results = [inspect(root, arch, args.clang) for root in roots]
            failed |= compare(arch, *results)
        return int(failed)


if __name__ == "__main__":
    raise SystemExit(main())
