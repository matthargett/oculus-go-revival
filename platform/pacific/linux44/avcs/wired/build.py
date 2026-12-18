#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""Build and inspect one offline ASoC card template, without a registration hook."""
import argparse
from pathlib import Path
import re
import subprocess
import sys

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE.parent))
from relink import flags, check

p = argparse.ArgumentParser(description=__doc__)
for key in ("out", "tree", "cc", "dest"):
    p.add_argument(key, type=Path)
a = p.parse_args()
out, tree, dest = a.out.resolve(), a.tree.resolve(), a.dest.resolve()
check(not any(dest.is_relative_to(x) for x in (tree, out)), "use private scratch")
dest.mkdir(mode=0o700)
tools = a.cc.absolute().parent
obj = dest / "pacific-wired.o"
opts = flags(out, "sound/soc/msm/.msm8996.o.cmd")
opts = [x.replace("msm8996", "pacific_wired") if x.startswith("-DKBUILD_")
        else x for x in opts]
subprocess.run([tools / "clang", *opts, "-I", tree / "sound/soc/msm",
                "-c", HERE / "pacific-wired.c", "-o", obj], cwd=out, check=True)
allowed = set("""
__stack_chk_fail __stack_chk_guard of_device_is_available of_device_is_compatible
of_find_property of_property_read_string of_property_read_u32_array
snd_soc_dai_get_channel_map snd_soc_dai_set_channel_map strcmp
""".split())
symbols = subprocess.check_output([tools / "llvm-nm", "-g", obj], text=True)
imports = {s.split()[-1] for s in symbols.splitlines() if s.split()[0] == "U"}
check(imports == allowed, f"review imports {imports ^ allowed}")
check(all(s.split()[0] == "U" for s in symbols.splitlines()), "global symbol emitted")
check(imports <= {s.split()[-1] for s in (out / "System.map").read_text().splitlines()
                  if s.strip()}, "kernel symbol missing")
sections = subprocess.check_output([tools / "llvm-objdump", "-h", obj], text=True)
check(".init" not in sections and "__ksymtab" not in sections, "unexpected hook")
for name, word in (("pacific_block_probe", "12800f80"), ("pacific_block_stream", "12800000")):
    text = subprocess.check_output([tools / "llvm-objdump", "-d",
                                   "--disassemble-symbols=" + name, obj], text=True)
    actual = re.findall(r"^\s*[0-9a-f]+:\s+([0-9a-f]{8})\s+", text, re.M)
    check(actual == [word, "d65f03c0"], f"unexpected {name} return {actual}")
print("PASS private AArch64 card, no registration or exports, probe=-125 startup=-1")
