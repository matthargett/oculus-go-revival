#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""Recompile three objects and check their version CRCs, without linking a kernel."""
import argparse
from hashlib import sha256
import json
from pathlib import Path
import subprocess
import sys

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE.parents[1]))
from relink import check, flags

FILES = {
    "drivers/mfd/wcd9xxx-slimslave.c":
        "3d99a7188d6349bca8c6d1ccc69fe29e014890bfdf9d6758720bb6d1217a4ec2",
    "sound/soc/codecs/wcd9335.c":
        "36c9b74c3b38440ea5f45f39818f9791b8f59607ba8982ea2dbfd2b39a54d66c",
    "sound/soc/msm/msm8996.c":
        "7cd9397eedff094e7ba921b41ea5d5ae8b23e1cb1ce45f829b323f0d848a6267",
}


def prepare(tree, dest):
    for name, digest in FILES.items():
        source = (tree / name).read_bytes()
        check(sha256(source).hexdigest() == digest, "unreviewed source " + name)
        (dest / name).parent.mkdir(parents=True, exist_ok=True)
        (dest / name).write_bytes(source)
    check(sha256((tree / "drivers/slimbus/slimbus.c").read_bytes()).hexdigest() ==
          "57ce4953e295bf6ec3ce491792fa029ccbb6e719d165db3ac0f64564d175d695",
          "unreviewed SLIMbus")
    subprocess.run(["patch", "-s", "-f", "-F0", "-p1"], cwd=dest, check=True,
                   input=(HERE / "pacific-wcd9335.patch").read_bytes())


def build(out, tree, tools, dest, name):
    source = tree / name
    obj = Path(name).with_suffix(".o")
    opts = flags(out, obj.parent / ("." + obj.name + ".cmd"))

    def run(*command, data=None):
        return subprocess.check_output(command, cwd=out, input=data)

    def compile(opts, label):
        wd = dest / label
        wd.mkdir(exist_ok=True)
        path = wd / obj.name
        clang = [tools / "clang", *opts]
        run(*clang, "-c", source, "-o", path)
        if b"__ksymtab" in run(tools / "llvm-objdump", "-h", path):
            preprocessed = run(*clang, "-E", "-D__GENKSYMS__", source)
            script = path.with_suffix(".ver")
            script.write_bytes(run(out / "scripts/genksyms/genksyms",
                                   "-r", "/dev/null", data=preprocessed))
            temp = wd / (".tmp_" + obj.name)
            path.rename(temp)
            run(tools / "ld.lld", "-r", "-o", path, temp, "-T", script)
        return path

    def symbols(path, crc=False):
        lines = run(tools / "llvm-nm", path).decode().splitlines()
        return {line.strip() for line in lines if (" __crc_" in line if crc
                                                   else line.strip().startswith("U "))}

    before = compile(opts, "before")
    check(before.read_bytes() == (out / obj).read_bytes(), "baseline mismatch " + name)
    ov = dest / (source.name + ".json")
    ov.write_text(json.dumps({"version": 0, "use-external-names": False, "roots": [
        {"type": "file", "name": str(source), "external-contents": str(dest / name)}]}))
    after = compile([*opts, "-ivfsoverlay", ov], "after")
    check(before.read_bytes() != after.read_bytes(), "missing change " + name)
    check(symbols(after, True) == symbols(before, True), "CRC drift " + name)
    added = symbols(after) - symbols(before)
    expected = {"U wcd9xxx_deinit_slimslave"} if source.name == "wcd9335.c" else set()
    check(added == expected, "unexpected imports " + repr(added))
    print(f"{obj.name} exact baseline, {len(symbols(after, True))} export CRCs unchanged")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    for key in ("out", "tree", "cc", "dest"):
        parser.add_argument(key, type=Path)
    a = parser.parse_args()
    out, tree, dest = a.out.resolve(), a.tree.resolve(), a.dest.resolve()
    check(not any(dest.is_relative_to(root) for root in (tree, out)), "use private scratch")
    check("CONFIG_PACIFIC_BOARD=y" in (out / ".config").read_text().splitlines(), "wrong board")
    check(" T wcd9xxx_deinit_slimslave\n" in (out / "System.map").read_text(), "missing symbol")
    dest.mkdir(mode=0o700)
    prepare(tree, dest)
    for name in FILES:
        build(out, tree, a.cc.absolute().parent, dest, name)


if __name__ == "__main__":
    main()
