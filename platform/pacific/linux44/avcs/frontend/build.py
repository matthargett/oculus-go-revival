#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""Build a single frontend-only ALSA registration check in a fresh private directory."""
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
    p.add_argument(n, type=Path)
a = p.parse_args()
out, tree, dest = a.out.resolve(), a.tree.resolve(), a.dest.resolve()
if any(dest.is_relative_to(x) for x in (tree, out)):
    raise SystemExit("use private scratch space")
if "# CONFIG_DEVTMPFS is not set" not in (out/".config").read_text().splitlines():
    raise SystemExit("devtmpfs must be disabled")
archive = subprocess.check_output([a.cc.absolute().parent / "llvm-ar", "t",
                                   out/"built-in.o"],text=True).splitlines()
for line in (here/"pins.txt").read_text().splitlines():
    name, shac, shao = line.split()
    for path, digest in ((tree/(name+".c"), shac), (out/(name+".o"), shao)):
        if hashlib.sha256(path.read_bytes()).hexdigest() != digest:
            raise SystemExit("unreviewed implementation " + path.name)
    if archive.count(str(out/(name+".o"))) != 1:
        raise SystemExit("missing built-in " + name)
dest.mkdir(mode=0o700)
text = (base/"pacific-avcs.c").read_text()
mark = "    state = q6core_is_adsp_ready();"
if text.count(mark) != 1:
    raise SystemExit("AVCS query changed")
text = text.replace(mark, mark+"\n    if (state == 1 || state == 5)\n        pacific_frontend_once();")
(dest/"pacific-avcs.c").write_text((here/"frontend.h").read_text()+text)
shutil.copyfile(base/"relink.py", dest/"relink.py")
subprocess.run([sys.executable,"-B",dest/"relink.py",out,a.cc,dest/"query","--extra"], check=True)
from audit import audit
audit(a.cc.absolute().parent, dest/"query")
