#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""Check likely satisfaction of strong imports by each DT_NEEDED closure."""
from stage_display import apex, VNDK, RUNTIME, SERVICE, PLUGINS, GPU
from dissect.extfs import ExtFS
import argparse
import json
from pathlib import Path
import subprocess

def read_symbols(readelf, data):
    table = subprocess.check_output([readelf, "--dyn-syms", "--wide", "-"], input=data)
    defs, refs = set(), set()
    for row in table.decode().splitlines():
        parts = row.split()
        if len(parts) < 8 or parts[4] not in ("GLOBAL", "WEAK"):
            continue
        symbol = parts[7]
        if parts[6] == "UND":
            if parts[4] == "GLOBAL":
                refs.add(symbol)
        elif parts[5] in ("DEFAULT", "PROTECTED"):
            defs.add(symbol.replace("@@", "@"))
            if "@@" in symbol:
                defs.add(symbol.split("@@")[0])
    return defs, refs

def inspect(s, v, framework, graph, readelf):
    runtime = apex(s, RUNTIME, framework)
    vndk = apex(s, VNDK, framework)
    tables = {}
    for p in graph:
        fs, base = next((fs, base) for fs, base in [(runtime, RUNTIME), (vndk, VNDK),
                                                    (v, "vendor"), (s, "")] if p.startswith(base))
        node = fs.get("/"+p[len(base):].lstrip("/"))
        tables[p] = read_symbols(readelf, node.open().read())
    for base in SERVICE + PLUGINS + [g for g in GPU if "vendor/" + g in graph]:
        seen, waiting = set(), ["vendor/" + base]
        defs, refs = set(), set()
        while waiting:
            item = waiting.pop()
            if item not in seen:
                seen.add(item)
                waiting += graph[item]
                defs.update(tables[item][0])
                refs.update(tables[item][1])
        mismatched = {sym for sym in refs-defs if "@" in sym and sym.split("@")[0] in defs}
        missing = refs-defs-mismatched
        print(base, len(seen), "objects", len(refs), "strong imports", len(missing),
              "missing", *sorted(missing)[:6], "version to confirm", *sorted(mismatched))

if __name__ == "__main__":
    cli = argparse.ArgumentParser(description=__doc__)
    for p in ("system", "vendor", "framework", "graph"):
        cli.add_argument(p, type=Path)
    cli.add_argument("--readelf", default="llvm-readelf")
    a = cli.parse_args()
    with a.system.open("rb") as f, a.vendor.open("rb") as v:
        inspect(ExtFS(f), ExtFS(v), json.loads(a.framework.read_text()),
                json.loads(a.graph.read_text()), a.readelf)
