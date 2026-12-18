#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""Check the companion's policy, HIDL manifest and ARM32 imports using signed image data."""
import argparse
import hashlib
import json
from pathlib import Path
import subprocess
from xml.etree import ElementTree as ET

from stage_sound32 import SERVICE, HAL, RUNTIME, VNDK, SYSTEM, VENDOR, verified, require, apex, verify, closure


def symbols(tool, n):
    rows = subprocess.check_output([tool, "--dyn-syms", "--wide", "-"], input=n.open().read())
    defs, refs = set(), set()
    for row in rows.decode().splitlines():
        parts = row.split()
        if len(parts) < 8 or parts[4] not in {"GLOBAL", "WEAK"}:
            continue
        sym = parts[7]
        if parts[6] == "UND":
            if parts[4] == "GLOBAL":
                refs.add(sym)
        elif parts[5] in {"DEFAULT", "PROTECTED"}:
            defs.add(sym.replace("@@", "@"))
            if "@@" in sym:
                defs.add(sym.split("@@")[0])
    return defs, refs


def audit(s, v, framework, out, tool):
    graph = json.loads((out/"dependencies.json").read_text())
    records = json.loads((out/"sound32.json").read_text())
    expected, entries = closure(s, v, framework, tool)
    require(graph == expected, "altered dependency manifest")
    require(len(records) == 39 and set(entries).issubset(records), "incorrect ODM contents")
    expected_hash = "4eb4e8ac2bc0ee998c290c34b2e3d8930273a119998a245fe2221d95f55450d2"
    require(hashlib.sha256((out/"sound32.sqfs").read_bytes()).hexdigest() == expected_hash,
            "image differs from the tested build")
    with subprocess.Popen(["unsquashfs", "-processors", "2", "-pf", "-", out/"sound32.sqfs"],
                          stdout=subprocess.PIPE) as task:
        with task.stdout:
            verify(task.stdout, {k:list(r) for k, r in records.items()})
        require(task.wait() == 0, "readback failed")
    def cat(path):
        return subprocess.check_output(["unsquashfs", "-processors", "2", "-cat", out/"sound32.sqfs", path])
    manifests = ET.fromstring(cat("etc/vintf/manifest.xml"))
    require({(n.findtext("name"), n.findtext("transport"), n.findtext("fqname")) for n in manifests} == {
        ("android.hardware.audio", "hwbinder", "@5.0::IDevicesFactory/default"),
        ("android.hardware.audio.effect", "hwbinder", "@5.0::IEffectsFactory/default")}, "incorrect service manifest")
    policy = ET.fromstring(cat("policy/audio_policy_configuration.xml"))
    includes = {n.get("href") for n in policy.iter("{http://www.w3.org/2001/XInclude}include")}
    require(includes == {"r_submix_audio_policy_configuration.xml", "audio_policy_volumes_drc.xml",
                       "default_volume_tables.xml"}, "invalid audio policy include")
    require([m.get("name") for m in policy.findall("modules/module")] == ["primary"], "extra primary HAL")
    submix = ET.fromstring(cat("policy/r_submix_audio_policy_configuration.xml"))
    require(submix.tag == "module" and submix.get("name") == "r_submix", "invalid submix")
    for p in includes:
        require("policy/" + p in records, "missing policy XML")
    require({p for p in records if p.startswith("lib/hw/")} == set(HAL), "extra HAL")
    require({p for p in records if p.startswith("bin/hw/")} == {SERVICE}, "extra daemon")
    for p in ('system/bin/audioserver', 'system/lib64/libaudiohal@5.0.so', 'system/lib64/android.hardware.audio@5.0.so',
              'system/lib64/android.hardware.audio.effect@5.0.so'):
        require(p in framework, p)
    routes = [(RUNTIME, apex(s, RUNTIME, framework)), (VNDK, apex(s, VNDK, framework))]
    tables = {}
    for p in graph:
        if p.startswith("apex/"):
            base, fs = next((base, fs) for base, fs in routes if p.startswith(base + "/"))
            node = fs.get(p[len(base):])
        else:
            node = (s if p.startswith("system/") else v).get("/" + p)
            require(hashlib.sha256(node.open().read()).hexdigest() == records[p][6], "non-donor ELF " + p)
        tables[p] = symbols(tool, node)
    for top in [SERVICE] + HAL:
        todo, seen = [top], set()
        defs, refs = set(), set()
        while todo:
            p = todo.pop()
            if p in seen:
                continue
            seen.add(p)
            todo.extend(graph[p])
            defs.update(tables[p][0])
            refs.update(tables[p][1])
        missing = refs-defs
        print(top, len(seen), "objects", len(refs), "imports", len(missing), "unresolved", *sorted(missing)[:4])
        require(not missing, "strong import mismatch")

if __name__ == "__main__":
    cli = argparse.ArgumentParser()
    for p in ("system", "vendor", "framework", "out"):
        cli.add_argument(p, type=Path)
    cli.add_argument("--readelf", default="llvm-readelf")
    a = cli.parse_args()
    with a.system.open("rb") as sf, a.vendor.open("rb") as vf:
        audit(verified(sf, SYSTEM), verified(vf, VENDOR), json.loads(a.framework.read_text()), a.out, a.readelf)
