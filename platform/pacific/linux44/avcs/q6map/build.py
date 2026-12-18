#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""Build the isolated MM5 plus disconnected Q6 receive-map diagnostic."""
import argparse
from hashlib import sha256
import json
from pathlib import Path
import shutil
import subprocess
import sys

HERE = Path(__file__).resolve().parent
BASE = HERE.parent
sys.path.insert(0, str(BASE))
from relink import check, flags

DRIVER = Path("sound/soc/msm/qdsp6v2/msm-dai-q6-v2")
SRC = DRIVER.with_suffix(".c")
OBJ = DRIVER.with_suffix(".o")


def preflight(out, tree, members):
    check("# CONFIG_DEVTMPFS is not set" in (out/".config").read_text().splitlines(),
          "devtmpfs must be disabled")
    for line in (BASE/"frontend/pins.txt").read_text().splitlines():
        name, shac, shao = line.split()
        for path, digest in ((tree/(name+".c"), shac), (out/(name+".o"), shao)):
            check(sha256(path.read_bytes()).hexdigest() == digest, "unreviewed " + path.name)
        check(members.count(str(out/(name+".o"))) == 1, "missing built-in " + name)
    # This fixes the two DPCM IDs in the descriptor at 4 and 30.
    check(sha256((tree/"sound/soc/msm/qdsp6v2/msm-pcm-routing-v2.h").read_bytes()).hexdigest() ==
          "38786448f1ee7027b379c3044f31e02a02eea59c774727159e1110bd7fba9de0",
          "unreviewed DPCM IDs")
    check(members.count(str(out/OBJ)) == 1, "missing Q6 driver")
    check(sha256((tree/SRC).read_bytes()).hexdigest() ==
          "4967a81000bd651855d866794353eb62ec8b3fd06b30ff20cb1d958d132e95b1",
          "unreviewed Q6 source")
    check(sha256((out/OBJ).read_bytes()).hexdigest() ==
          "8c6c9af4eb5d6524204aae6f98e73afb8e7316a867b87f93f8c65a49f9f98039",
          "unreviewed Q6 object")


def patch(tree, dest):
    local = dest / SRC
    local.parent.mkdir(parents=True)
    shutil.copyfile(tree / SRC, local)
    subprocess.run(["patch", "-f", "-p1", "-s", "-F0"], input=(HERE/"check-map.patch").read_bytes(),
                   cwd=dest, check=True)
    return local


def build(out, tree, cc, dest):
    tools = cc.absolute().parent

    def tool(name, *args):
        return subprocess.check_output([tools/name, *args], cwd=out)

    def members(archive):
        return tool("llvm-ar", "t", archive).decode().splitlines()

    original = members(out/"built-in.o")
    preflight(out, tree, original)
    dest.mkdir(mode=0o700)
    local = patch(tree, dest)
    overlay = dest/"overlay.json"
    overlay.write_text(json.dumps({"version": 0, "use-external-names": False, "roots": [
        {"type": "file", "name": str(tree/SRC), "external-contents": str(local)}]}))
    opts = flags(out, OBJ.parent/("."+OBJ.name+".cmd"))
    before, after = dest/"original.o", dest/OBJ.name
    tool("clang", *opts, "-c", tree/SRC, "-o", before)
    check(before.read_bytes() == (out/OBJ).read_bytes(), "Q6 baseline mismatch")
    tool("clang", *opts, "-ivfsoverlay", overlay, "-c", tree/SRC, "-o", after)
    check(after.read_bytes() != before.read_bytes(), "missing Q6 change")
    added = set(tool("llvm-nm","-u",after).splitlines()) - set(tool("llvm-nm","-u",before).splitlines())
    check(all(line.split()[-1] in (b"bcmp", b"memcmp", b"__stack_chk_fail", b"__stack_chk_guard")
              for line in added), "unexpected added driver imports " + repr(added))
    print("Exact Q6 baseline. Added driver imports", sorted(added), flush=True)
    updated = original.copy()
    updated[updated.index(str(out/OBJ))] = str(after)
    archive = dest/"built-in.o"
    tool("llvm-ar", "--format=gnu", "rcST", archive, *updated)
    check(members(archive) == updated, "unexpected thin archive change")
    text = (BASE/"pacific-avcs.c").read_text()
    mark = "    state = q6core_is_adsp_ready();"
    check(text.count(mark) == 1, "AVCS query changed")
    text = text.replace(mark, mark+"\n    if (state == 1 || state == 5)\n        pacific_check_slots();")
    (dest/"pacific-avcs.c").write_text((HERE/"q6map.h").read_text()+text)
    shutil.copyfile(BASE/"relink.py", dest/"relink.py")
    shadow = dest/"input"
    shadow.mkdir()
    for file in out.iterdir():
        (shadow/file.name).symlink_to(archive if file.name == archive.name else file)
    query = dest/"query"
    subprocess.run([sys.executable,"-B",dest/"relink.py",shadow,cc,query,"--extra"],check=True)
    for sub in ("usr","scripts",".config","arch/arm64/boot/dts"):
        (query/sub).unlink()
        (query/sub).symlink_to(out/sub)
    shutil.rmtree(shadow)
    from audit import audit
    audit(tools, out, query)


if __name__ == "__main__":
    p = argparse.ArgumentParser(description=__doc__)
    for n in ("out","tree","cc","dest"):
        p.add_argument(n, type=Path)
    a = p.parse_args()
    out, tree, dest = a.out.resolve(), a.tree.resolve(), a.dest.resolve()
    check(not any(dest.is_relative_to(x) for x in (tree, out)), "use private scratch")
    build(out, tree, a.cc, dest)
