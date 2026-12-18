#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""Relink only the one-shot diagnostic. Pin the client's token and memory ABI."""
import argparse
import hashlib
from pathlib import Path
import shutil
import subprocess
import sys

here = Path(__file__).resolve().parent
base = here.parent
p = argparse.ArgumentParser(description=__doc__)
for n in ("out","tree","cc","dest"):
    p.add_argument(n,type=Path)
p.add_argument("--memory", action="store_true", help="non-tunneled PCM readback")
a = p.parse_args()
out, tree, dest = a.out.resolve(), a.tree.resolve(), a.dest.resolve()
if any(dest.is_relative_to(root) for root in (out,tree)):
    raise SystemExit("use private scratch space")
members = subprocess.check_output([a.cc.absolute().parent / "llvm-ar", "t", out / "built-in.o"])
for stem, source, obj in (
    ("sound/soc/msm/qdsp6v2/q6asm",
     "c87cdaae3de0d07901729079dcab88bc788a0d154b8844b934dae1d231bdb05c",
     "316656cedaacc4efd08f83261c5d5c31a61add03f6871f89909068534325646a"),
    ("drivers/soc/qcom/qdsp6v2/msm_audio_ion",
     "40789c59b2dbb4df8acd436c8193d50c584f9c7f4b97c72bb5c849dc554f0429",
     "e13f5585bd7c1e67ab3f46180c3613181cf0278853b534cb133950b15e41986a"),
):
    c, o = tree / (stem + ".c"), out / (stem + ".o")
    if (hashlib.sha256(c.read_bytes()).hexdigest() != source or
        hashlib.sha256(o.read_bytes()).hexdigest() != obj or
        members.decode().splitlines().count(str(o)) != 1):
        raise SystemExit("unreviewed QDSP6 implementation")
dest.mkdir(mode=0o700)
s = (base / "pacific-avcs.c").read_text()
marker = "    state = q6core_is_adsp_ready();"
if s.count(marker) != 1 or s.count("atomic_cmpxchg(&avcs_attempted, 0, 1)") != 1:
    raise SystemExit("AVCS guard or dispatch changed")
fn = "pacific_ram_pcm" if a.memory else "pacific_asm_silence"
s = s.replace(marker, marker + f"\n    if (state == 1 || state == 5)\n        {fn}();")
(dest / "pacific-avcs.c").write_text((here / ("memory.h" if a.memory else "silence.h")).read_text()+s)
shutil.copyfile(base / "relink.py", dest / "relink.py")
subprocess.run([sys.executable, "-B", dest / "relink.py", out, a.cc,
                dest / "query", "--extra"], check=True)
from audit import audit
audit(a.cc.absolute().parent, dest / "query", a.memory)
