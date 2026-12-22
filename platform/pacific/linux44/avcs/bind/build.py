#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""Build a temporary ASoC bind-and-cancel probe on the pinned Pacific 4.4 kernel."""
import argparse
import hashlib
from pathlib import Path
import shutil
import subprocess
import sys

here = Path(__file__).resolve().parent
base = here.parent
p = argparse.ArgumentParser(description=__doc__)
for key in ("out", "tree", "cc", "dest"):
    p.add_argument(key,type=Path)
a = p.parse_args()
out, tree, dest = a.out.resolve(), a.tree.resolve(), a.dest.resolve()
if any(dest.is_relative_to(path) for path in (out, tree)):
    raise SystemExit("keep diagnostic files outside the kernel trees")
# Strictly pin both the source and the linked code. The order of callbacks
# and the unconditional early return after a failed card probe are critical.
for f, sha in (
    (tree / "sound/soc/soc-core.c", "42bcc5694f8045a1e096c1639cb55ffb086205ec6b83ae34c09041eee93ca2cc"),
    (out / "sound/soc/soc-core.o", "cb8f78368a5698ebed3d1addd8651a6a424805f536e51ab9496e0f984ab37ba0"),
):
    if hashlib.sha256(f.read_bytes()).hexdigest() != sha:
        raise SystemExit("unreviewed ASoC implementation")
members = subprocess.check_output([a.cc.absolute().parent / "llvm-ar", "t", out / "built-in.o"])
if members.decode().splitlines().count(str(out / "sound/soc/soc-core.o")) != 1:
    raise SystemExit("unreviewed kernel archive")
dest.mkdir(mode=0o700)
s = (base / "pacific-avcs.c").read_text()
hook = "    state = q6core_is_adsp_ready();"
if s.count(hook) != 1:
    raise SystemExit("AVCS implementation changed")
s = s.replace(hook, hook + "\n    if (state == 1 || state == 5)\n        pacific_bind_only();")
(dest / "pacific-avcs.c").write_text((here / "bind.h").read_text()+s)
shutil.copyfile(base / "relink.py", dest / "relink.py")
subprocess.run([sys.executable, "-B", dest / "relink.py", out, a.cc,
                dest / "query", "--extra"], check=True)
sys.path.insert(0, str(here))
from audit import audit
audit(a.cc.absolute().parent, dest / "query")
