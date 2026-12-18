#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""Exercise the actual MDSS atomic fence helper in a host-only harness."""
import argparse
from hashlib import sha256
import os
from pathlib import Path
import shlex
import subprocess
import tempfile

HERE = Path(__file__).resolve().parent
SOURCE = Path("drivers/video/fbdev/msm/mdss_mdp_layer.c")
ORIGINAL = "337948731aa0b590b79534d0b7c16690c8beaaac953a95b3c12f41815a6faa20"
PATCHED = "a96ff205e932fe4f9e295929b9fecdc822a95c1a3b9fdf0601ab93955a44e825"


def variants(tree, work):
    data = (tree / SOURCE).read_bytes()
    digest = sha256(data).hexdigest()
    if digest not in (ORIGINAL, PATCHED):
        raise SystemExit("Expected the pinned Pacific mdss_mdp_layer.c after prepare.py")
    local = work / SOURCE
    local.parent.mkdir(parents=True)
    local.write_bytes(data)
    change = (HERE / "pacific-present.patch").read_bytes()
    opts = ["-R"] if digest == PATCHED else []
    subprocess.run(["patch", "-s", "-p1", "-f", "-F0", *opts], cwd=work,
                   input=change, check=True)
    if digest == PATCHED:
        before, after = local.read_bytes(), data
    else:
        before, after = data, local.read_bytes()
    if sha256(before).hexdigest() != ORIGINAL or sha256(after).hexdigest() != PATCHED:
        raise SystemExit("Unexpected patch output")
    return before.decode(), after.decode()


def split(source):
    start = source.index("static int __handle_buffer_fences(")
    end = source.index("\n}", start) + 2
    return source[:start], source[start:end], source[end:]


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("tree", type=Path)
    parser.add_argument("--cc", default=os.environ.get("HOSTCC", "cc"))
    args = parser.parse_args()
    with tempfile.TemporaryDirectory() as temp:
        work = Path(temp)
        before, after = variants(args.tree, work)
        if split(before)[::2] != split(after)[::2]:
            raise SystemExit("Unexpected changes outside the atomic handler")
        for label, text, flags in (
            ("original", before, ["-DBASELINE", "-DCONFIG_PACIFIC_BOARD"]),
            ("generic", after, []),
            ("Pacific", after, ["-DCONFIG_PACIFIC_BOARD"]),
        ):
            (work / "handler.inc").write_text(split(text)[1] + "\n")
            exe = work / "host-check"
            subprocess.run([*shlex.split(args.cc), "-std=c11", "-O2", "-Wall",
                            "-Wextra", "-Werror", *flags, "-I", work,
                            HERE / "test-present.c", "-o", exe], check=True, cwd=work)
            print(label, flush=True)
            subprocess.run([exe], check=True, cwd=work)


if __name__ == "__main__":
    main()
