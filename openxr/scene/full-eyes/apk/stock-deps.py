#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""Extract the local Go API 25 libraries used by the offscreen ABI tests."""
import argparse
import hashlib
import os
from pathlib import Path
import re
import subprocess
from tempfile import TemporaryDirectory

from dissect.extfs import ExtFS

BIONIC = ("libdl.so", "libm.so", "libc.so")
WRAPPERS = ("libEGL.so", "libGLESv1_CM.so", "libGLESv2.so", "libGLESv3.so")
DRIVERS = ("libEGL_adreno.so", "libGLESv2_adreno.so", "libGLESv1_CM_adreno.so",
           "eglSubDriverAndroid.so")
GPU = (
    "adreno_utils", "backtrace", "base", "binder", "c++", "cutils", "gsl",
    "hardware", "llvm-glnext", "log", "lzma", "memalloc", "q3dtools_adreno",
    "qdMetaData", "qdutils", "qservice", "sync", "ui", "unwind", "utils", "z",
)
FOLDERS = ("/system/lib64", "/system/vendor/lib64", "/system/vendor/lib64/egl",
           "/system/lib64/hw")


def read_file(fs, path):
    with fs.get(path).open() as f:
        data = f.read()
    if data[:6] != b"\x7fELF\x02\x01" or data[18:20] != b"\xb7\0":
        raise ValueError(f"expected AArch64 ELF at {path}")
    return data


def read_library(fs, name):
    if not re.fullmatch(r"lib[A-Za-z0-9_+.\-]+\.so", name):
        raise ValueError(f"invalid DT_NEEDED entry {name!r}")
    for folder in FOLDERS:
        try:
            return read_file(fs, f"{folder}/{name}")
        except FileNotFoundError:
            continue
    raise FileNotFoundError(name)


def deps(data, elf):
    out = subprocess.run([elf, "-d", "-"], input=data, stdout=subprocess.PIPE,
                         check=True).stdout.decode("ascii")
    names = re.findall(r"\(NEEDED\)\s+Shared library: \[([^\]]+)\]", out)
    if len(names) != out.count("(NEEDED)"):
        raise ValueError("could not parse DT_NEEDED")
    return names


def extract(fs, elf, out):
    for name in ("egl", "gld", "go-libs", "go-bionic", "extra"):
        (out / name).mkdir(mode=0o700)
    bionic = out / "go-bionic"
    linker = bionic / "linker64"
    linker.write_bytes(read_file(fs, "/system/bin/linker64"))
    linker.chmod(0o700)
    for n in BIONIC:
        (bionic / n).write_bytes(read_library(fs, n))

    # The recovery image needs these dispatch wrappers and drivers at
    # fixed paths. In particular /vendor/lib64/ also contains a different
    # file named libEGL_adreno.so. Only use the actual egl/ driver.
    for n in WRAPPERS:
        (out / "egl" / n).write_bytes(read_file(fs, "/system/lib64/" + n))
    for n in DRIVERS:
        (out / "egl" / n).write_bytes(read_file(fs, "/system/vendor/lib64/egl/" + n))
    gralloc = "gralloc.msm8996.so"
    (out / "egl" / gralloc).write_bytes(read_file(fs, "/system/lib64/hw/" + gralloc))

    # Additional dependencies of drivers opened via dlopen.
    seen = set(WRAPPERS + BIONIC + DRIVERS + (gralloc,))
    for stem in GPU:
        n = f"lib{stem}.so"
        (out / "gld" / n).write_bytes(read_library(fs, n))
        seen.add(n)

    for root, folder in (("libandroid.so", "go-libs"), ("libmediandk.so", "extra")):
        pending = [root]
        while pending:
            n = pending.pop()
            if n in seen:
                continue
            seen.add(n)
            data = read_library(fs, n)
            (out / folder / n).write_bytes(data)
            pending.extend(deps(data, elf))
    manifest = [f"{hashlib.sha256(p.read_bytes()).hexdigest()}  {p.relative_to(out)}\n"
                for p in sorted(out.glob("*/*"))]
    (out / "SHA256SUMS").write_text("".join(manifest), encoding="ascii")
    print(f"staged {len(manifest)} local files including the stock interpreter")


def main():
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument("system", type=Path, help="raw Go ext4 system image from this device")
    p.add_argument("output", type=Path, help="new private output directory")
    args = p.parse_args()
    ndk = Path(os.environ["ANDROID_NDK_HOME"])
    elf, = ndk.glob("toolchains/llvm/prebuilt/*/bin/llvm-readelf")
    if args.output.exists() or args.output.is_symlink():
        p.error("use a fresh output directory")
    os.umask(0o077)
    with args.system.open("rb") as f, TemporaryDirectory(dir=args.output.parent) as td:
        tmp = Path(td)
        extract(ExtFS(f), elf, tmp)
        tmp.rename(args.output)


if __name__ == "__main__":
    main()
