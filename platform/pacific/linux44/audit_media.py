#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""Check the lab media volume and software codec service without starting either."""
import argparse
import hashlib
import json
from pathlib import Path
import re
import stat
import subprocess
from xml.etree import ElementTree as ET

from audit_sound32 import symbols
from stage_sound32 import SYSTEM, VENDOR, apex, closure, player, require, verified, verify

SW = "apex/com.android.media.swcodec"
DIGEST = "28c11abc486ce032c6725af93e30be7c06ba8c5120ca68c5af95552e06528a6c"


def check_symbols(graph, nodes, tool, roots):
    table = {p: symbols(tool, n) for p,n in nodes.items()}
    fallback = set()
    for entry in roots:
        todo = [entry]
        seen, defs, refs = set(), set(), set()
        while todo:
            p = todo.pop()
            if p in seen:
                continue
            seen.add(p)
            todo.extend(graph[p])
            defs.update(table[p][0])
            refs.update(table[p][1])
        # Some public LLNDK imports name a version while the corresponding
        # system ELF exports a bare symbol. Count these separately.
        unknown = {r for r in refs - defs if r.split("@")[0] not in defs}
        require(not unknown, entry + " unresolved names " + repr(sorted(unknown)[:5]))
        fallback.update(refs - defs)
    print(len(roots), "roots,", len(table), "ELFs, no missing symbol names,",
          len(fallback), "version fallbacks to check at runtime")


def check_c2_manifest(data):
    root = ET.fromstring(data)
    require(root.tag == "manifest" and root.get("type") == "framework"
            and len(root.findall("hal")) == 1, "software codec manifest")
    require([root.findtext("hal/" + p) for p in ("name","transport","version",
            "interface/name","interface/instance")] == [
            "android.hardware.media.c2", "hwbinder", "1.2", "IComponentStore", "software"], "C2")


def software(system, framework, tool):
    xml = "system/etc/vintf/manifest/manifest_media_c2_software.xml"
    data = system.get("/" + xml).open().read()
    require(framework[xml][6] == hashlib.sha256(data).hexdigest(), "C2 manifest mismatch")
    check_c2_manifest(data)
    sw = apex(system, SW, framework)
    available = {}
    for fs, path, target in [(sw, "/lib64", SW + "/lib64"), (system, "/system/lib64", "system/lib64"),
            (apex(system, "apex/com.android.runtime", framework), "/lib64/bionic",
             "apex/com.android.runtime/lib64/bionic")]:
        for name, n in fs.get(path).listdir().items():
            p = target + "/" + name
            if n.filetype == stat.S_IFREG and name.endswith(".so") and (fs is not system or p in framework):
                available.setdefault(name, (p, n))
    todo = [(SW + "/bin/mediaswcodec", sw.get("/bin/mediaswcodec"))]
    todo += [v for k,v in available.items() if k.startswith("libcodec2_soft_")]
    roots = [p for p,_ in todo]
    graph, nodes = {}, {}
    while todo:
        p,n = todo.pop()
        if p in nodes:
            continue
        data = n.open().read()
        require(data[:5] == b"\x7fELF\x02" and data[18:20] == b"\xb7\0", "not aarch64 " + p)
        if p.startswith("system/"):
            require(hashlib.sha256(data).hexdigest() == framework[p][6], p)
        table = subprocess.check_output([tool, "-d", "-"], input=data).decode()
        nodes[p] = n
        graph[p] = []
        for name in re.findall(r"NEEDED.+?\[(.*?)\]", table):
            require(name in available, p + " missing " + name)
            graph[p].append(available[name][0])
            todo.append(available[name])
    require(len(nodes) == 112, "unexpected swcodec closure")
    check_symbols(graph, nodes, tool, roots)


def check(system, vendor, framework, out, tool):
    records = json.loads((out/"sound32.json").read_text())
    image = out/"sound32.sqfs"
    require(hashlib.sha256(image.read_bytes()).hexdigest() == DIGEST, "volume changed")
    with subprocess.Popen(["unsquashfs", "-processors", "2", "-pf", "-", image],
                          stdout=subprocess.PIPE) as task:
        with task.stdout:
            verify(task.stdout, {k:list(r) for k,r in records.items()})
        require(task.wait() == 0, "readback")
    expected = json.loads((out/"dependencies.json").read_text())
    require(expected["audio"] == closure(system, vendor, framework, tool)[0], "audio dependencies")
    graph, nodes = player(system, framework, tool)
    require(expected["player"] == graph, "media dependencies")
    for p,n in nodes.items():
        require(hashlib.sha256(n.open().read()).hexdigest() == records[p][6], p)
    bases = {p:apex(system, p, framework) for p in ("apex/com.android.runtime",
             "apex/com.android.i18n", "apex/com.android.os.statsd")}
    for p in graph:
        if p.startswith("apex/"):
            base = "/".join(p.split("/")[:2])
            nodes[p] = bases[base].get(p[len(base):])
    check_symbols(graph, nodes, tool, ["system/bin/mediaserver"])
    software(system, framework, tool)


if __name__ == "__main__":
    cli = argparse.ArgumentParser(description=__doc__)
    for p in ("system","vendor","framework","out"):
        cli.add_argument(p, type=Path)
    cli.add_argument("--readelf", default="llvm-readelf")
    a = cli.parse_args()
    with a.system.open("rb") as s, a.vendor.open("rb") as v:
        check(verified(s, SYSTEM), verified(v, VENDOR), json.loads(a.framework.read_text()), a.out, a.readelf)
