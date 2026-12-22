#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""Raise only the ASoC DAI names reader's size cap in a private RAM lab kernel."""
import argparse
import json
from pathlib import Path
import subprocess
import sys

here = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(here))
from relink import check, flags

p = argparse.ArgumentParser(description=__doc__)
for n in ("out", "tree", "cc", "dest"):
    p.add_argument(n, type=Path)
a = p.parse_args()
out, tree, dest = a.out.resolve(), a.tree.resolve(), a.dest.resolve()
tools = a.cc.absolute().parent
check(not any(dest.is_relative_to(path) for path in (out,tree)), "use private scratch space")
dest.mkdir(mode=0o700)
source = tree / "sound/soc/soc-core.c"
obj = out / "sound/soc/soc-core.o"
opts = flags(out, "sound/soc/.soc-core.o.cmd")


def tool(name, *args):
    return subprocess.check_output([tools / name, *args], cwd=out)


def compile_core(wide):
    work = dest / ("wide" if wide else "original")
    work.mkdir()
    code = source.read_text()
    start = code.index("static ssize_t dai_list_read_file(")
    end = code.index("\n}", start)
    body = code[start:end]
    check(body.count("PAGE_SIZE")==4 and "mutex_lock(&client_mutex)" in body,
          "unexpected DAI reader implementation")
    if wide:
        code = code[:start] + body.replace("PAGE_SIZE", "(4 * PAGE_SIZE)") + code[end:]
    local = work / source.name
    local.write_text(code)
    overlay = work / "overlay.json"
    overlay.write_text(json.dumps({"version":0,"use-external-names":False,"roots":[
        {"type":"file","name":str(source),"external-contents":str(local)}]}))
    cc = [*opts, "-ivfsoverlay", overlay]
    tmp, target = work / ".tmp_soc-core.o", work / "soc-core.o"
    tool("clang", *cc, "-c", "-o", tmp, source)
    preprocessed = tool("clang", "-D__GENKSYMS__", "-E", *cc, source)
    versions = subprocess.check_output([out / "scripts/genksyms/genksyms"],
                                       input=preprocessed, cwd=out)
    script = work / "export.ver"
    script.write_bytes(versions)
    tool("ld.lld", "-EL", "-maarch64elf", "-r", "-o", target, tmp, "-T", script)
    if not wide:
        check(target.read_bytes() == obj.read_bytes(), "soc-core.o baseline mismatch")
        print("soc-core.o baseline bit-exact")
    else:
        check(versions == (dest / "original/export.ver").read_bytes(), "symbol version changed")
        check(target.read_bytes() != obj.read_bytes(), "reader change missing")
    return target


compile_core(False)
new = compile_core(True)
archive = dest / "built-in.o"
members = tool("llvm-ar", "t", out / "built-in.o").decode().splitlines()
check(members.count(str(obj)) == 1 and all(Path(f).is_absolute() for f in members),
      "expected full-path kernel thin archive")
members[members.index(str(obj))] = str(new)
tool("llvm-ar", "--format=gnu", "rcST", archive, *members)
check(tool("llvm-ar", "t", archive).decode().splitlines() == members, "archive members changed")

# A private overlay reuses the existing relinker without changing its source
# or any input. Only the top-level thin archive differs from the Kbuild tree.
shadow = dest / "input"
shadow.mkdir()
for entry in out.iterdir():
    (shadow / entry.name).symlink_to(archive if entry.name == archive.name else entry)
from relink import run
run(shadow, a.cc, dest / "query", True)
