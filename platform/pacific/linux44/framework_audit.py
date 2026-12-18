#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""Inspect verified Lineage 21 Sailfish ext4 images offline. No extraction or device access."""
import argparse
from collections import Counter
from io import BytesIO
from pathlib import Path
import re
import stat
import zipfile
import zlib

from dissect.extfs import ExtFS

MIB = 1 << 20
# Accounting scenario only. This does not change the properties, app
# requirements, VINTF or SELinux policy of the dual-ABI phone build.
EXCLUDE = (
    "/system/product/app/", "/system/product/priv-app/", "/system/product/media/",
    "/system/product/lib/", "/system/system_ext/lib/", "/system/lib/",
    "/system/framework/arm/", "/system/framework/oat/arm/",
    "/vendor/app/", "/vendor/firmware/", "/vendor/lib/",
    "/vendor/etc/fstab.", "/vendor/etc/init/", "/vendor/bin/",
)


def regular(node, limit=96 << 20):
    if node.filetype != stat.S_IFREG or not 0 < node.size <= limit:
        raise ValueError("expected bounded regular file")
    data = node.open().read()
    if len(data) != node.size:
        raise ValueError("short read")
    return data


def walk(node, prefix=""):
    if node.filetype == stat.S_IFDIR:
        for name, child in node.listdir().items():
            if name not in (".", ".."):
                yield from walk(child, prefix + "/" + name)
    elif node.filetype == stat.S_IFREG:
        yield prefix, node


def estimate(system, vendor, compress):
    counts = Counter()
    for fs, prefix in ((system, ""), (vendor, "/vendor")):
        for path, node in walk(fs.get("/"), prefix):
            counts["all regular files"] += node.size
            if path.startswith(EXCLUDE):
                continue
            if path.startswith("/system/system_ext/priv-app/") and path.split("/")[4] not in (
                    "SystemUI", "TrebuchetQuickStep", "Settings", "LineageParts"):
                continue
            counts["candidate regular files"] += node.size
            counts["candidate rounded to pages"] += (node.size + 4095) & ~4095
            if compress:
                with node.open() as stream:
                    while True:
                        block = stream.read(128 << 10)
                        if not block:
                            break
                        counts["128 KiB deflate estimate"] += min(len(block), len(zlib.compress(block, 1)))
    for k, n in counts.items():
        print(f"{k} {n} bytes ({n/MIB:.1f} MiB)")


def classpaths(fs, root):
    out = set()
    try:
        entries = fs.get(root + "/etc/classpaths").listdir()
    except FileNotFoundError:
        return out
    # Inventory only. derive_classpath must apply the API gates and order.
    for name, entry in entries.items():
        if name.endswith(".pb"):
            out.update(s.decode() for s in re.findall(rb"/(?:apex|system)/[\w.+/-]+\.jar", regular(entry)))
    return out


def modules(system):
    expected = classpaths(system, "/system")
    present = {p for p, _ in walk(system.get("/system/framework"), "/system/framework")}
    packages = users = size = 0
    for name, entry in system.get("/system/apex").listdir().items():
        if name in (".", ".."):
            continue
        if not name.endswith(".apex"):
            raise ValueError("unexpected APEX container")
        with zipfile.ZipFile(BytesIO(regular(entry))) as z:
            if z.getinfo("apex_payload.img").file_size > 96 << 20:
                raise ValueError("oversized inner image")
            apex = ExtFS(BytesIO(z.read("apex_payload.img")))
        packages += 1
        size += entry.size
        jars = classpaths(apex, "")
        users += bool(jars)
        expected.update(jars)
        present.update(p for p, _ in walk(apex.get("/"), "/apex/" + name[:-5]))
    needed = expected | {"/apex/com.android.runtime/bin/linker64",
                         "/apex/com.android.runtime/bin/linkerconfig",
                         "/apex/com.android.art/bin/dalvikvm64",
                         "/apex/com.android.art/lib64/libart.so",
                         "/apex/com.android.sdkext/bin/derive_classpath",
                         "/system/framework/framework-res.apk",
                         "/system/framework/services.jar"}
    if needed - present:
        raise ValueError(f"missing framework files {sorted(needed-present)}")
    print(f"APEX {packages} packages ({size/MIB:.1f} MiB), {users} contribute classpath declarations")
    print(f"JAR paths {len(expected)} resolved across system and {len({p.split('/')[2] for p in expected if p.startswith('/apex/')})} APEXes")


def init(system, vendor):
    rc = regular(system.get("/system/etc/init/hw/init.rc")).decode()
    sequence = ("exec_start apexd-bootstrap", "restart apexd", "wait_for_prop apexd.status activated",
                "perform_apex_config", "exec_start derive_classpath",
                "load_exports /data/system/environ/classpath", "exec_start art_boot",
                "start odsign", "wait_for_prop odsign.verification.done 1")
    pos = 0
    for step in sequence:
        pos = rc.index(step, pos) + len(step)
    props = regular(vendor.get("/build.prop")).decode().splitlines()
    print("vendor", *[p for p in props if p.startswith(("ro.zygote=", "ro.apex.updatable=", "ro.product.first_api_level="))])
    if "--start-system-server" not in regular(system.get("/system/etc/init/hw/init.zygote64.rc")).decode():
        raise ValueError("missing zygote system_server option")
    fstab = regular(vendor.get("/etc/fstab.sailfish")).decode()
    if any("/data " in line and "formattable" in line for line in fstab.splitlines()):
        print("EXCLUDE donor fstab, which marks physical userdata formattable")
    if "exec_start update_verifier_nonencrypted" in rc:
        print("EXCLUDE donor zygote-start A/B verifier, which can change slot metadata")
    print("normal init depends on", " -> ".join(sequence))


def main():
    cli = argparse.ArgumentParser(description=__doc__)
    cli.add_argument("system", type=Path)
    cli.add_argument("vendor", type=Path)
    cli.add_argument("--estimate-deflate", action="store_true")
    args = cli.parse_args()
    with args.system.open("rb") as f, args.vendor.open("rb") as v:
        system, vendor = ExtFS(f), ExtFS(v)
        init(system, vendor)
        modules(system)
        estimate(system, vendor, args.estimate_deflate)


if __name__ == "__main__":
    main()
