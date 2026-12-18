#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""Fault-inject each SLIMbus channel reservation into the patched driver on a host."""
import argparse
import os
from pathlib import Path
import shlex
import subprocess
import tempfile
from build import prepare, HERE


def function(src, start):
    pos = src.index(start)
    return src[pos:src.index("\n}", pos) + 2]


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("tree", type=Path)
    parser.add_argument("--cc", default=os.environ.get("HOSTCC", "cc"))
    a = parser.parse_args()
    with tempfile.TemporaryDirectory() as t:
        dest = Path(t)
        prepare(a.tree, dest)
        mfd = (dest / "drivers/mfd/wcd9xxx-slimslave.c").read_text()
        codec = (dest / "sound/soc/codecs/wcd9335.c").read_text()
        funcs = mfd[mfd.index("static int pacific_wcd9335_channels("):
                    mfd.index("/* Enable slimbus slave device for RX path */")]
        handler = function(codec, "static int tasha_set_channel_map(")
        (dest / "channels.inc").write_text(funcs + handler + "\n")
        exe = dest / "host"
        subprocess.run([*shlex.split(a.cc), "-O2", "-std=c11", "-Wall", "-Wextra",
                        "-Werror", "-Wno-sign-compare", "-I", dest, HERE / "test.c", "-o", exe],
                       cwd=dest, check=True)
        subprocess.run([exe], cwd=dest, check=True)


if __name__ == "__main__":
    main()
