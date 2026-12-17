"""Compare trusted Linux UAPI declarations via the cross compiler, without running any binary."""

import argparse
import json
import re
import subprocess
from pathlib import Path

HEADERS = ("msm_kgsl.h", "msm_mdp.h", "oculus/minisensor.h", "oculus/lis2mdl.h")


def compile_header(compiler, path):
    if not path.is_file():
        return None
    text = path.read_text().replace("\\\n", " ")
    names = set(re.findall(r"^#define\s+([A-Z0-9_]+)\s+_IO[A-Z]*\s*\(", text, re.M))
    entries = {name: "(unsigned)" + name for name in sorted(names)}
    for kind in ("minisensor", "lis2mdl"):
        if path.stem == kind:
            for record in ("event", "reg_operation", "pm_config", "interrupt_config"):
                name = kind + "_" + record
                entries["size_" + name] = "sizeof(struct " + name + ")"
            entries["offset_payload"] = "offsetof(struct " + kind + "_event, data)"
    source = """#include <stdint.h>
#include <stddef.h>
#include <sys/ioctl.h>
#ifndef __user
#define __user
#endif
"""
    source += '#include "' + path.name + '"\n'
    for name, expr in entries.items():
        source += "const unsigned long long port_" + name + " = " + expr + ";\n"
    ir = subprocess.run([compiler, "-std=gnu11", "-I", str(path.parent), "-x", "c", "-",
                         "-S", "-emit-llvm", "-o", "-"], input=source, text=True,
                        stdout=subprocess.PIPE, check=True).stdout
    values = dict(re.findall(r"^@port_(\w+) = .*?constant i64 (\d+)", ir, re.M))
    if values.keys() != entries.keys() or not values:
        raise ValueError("Could not account for all constants in " + str(path))
    return {key: int(value) for key, value in values.items()}


def compare(base, candidate):
    if base is None:
        raise ValueError("missing reference header")
    if candidate is None:
        return {"missing_header": True}
    return {"matching": sum(candidate.get(k) == v for k, v in base.items()),
            "removed": sorted(base.keys() - candidate.keys()),
            "added": sorted(candidate.keys() - base.keys()),
            "changed": {key: [hex(base[key]), hex(candidate[key])]
                        for key in sorted(base.keys() & candidate.keys()) if base[key] != candidate[key]}}


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("compiler", help="NDK clang wrapper for the target API and ABI")
    parser.add_argument("pacific", type=Path)
    parser.add_argument("candidate", type=Path)
    args = parser.parse_args()
    report = {}
    for name in HEADERS:
        base, candidate = [compile_header(args.compiler, root / "include/uapi/linux" / name)
                           for root in (args.pacific, args.candidate)]
        delta = compare(base, candidate)
        if name.startswith("oculus/"):
            delta["reference_layout"] = {k: v for k, v in base.items() if k.islower()}
        report[name] = delta
    print(json.dumps(report, indent=2))
