#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""Compare all SquashFS data and metadata with the host staging manifest."""
import argparse
import io
import hashlib
import json
from pathlib import Path
import re
import struct
import subprocess
import zipfile

from stage_framework import (BPF_OBJECTS, EPOCH, MIB, SERVICE_BINS,
                             check_service_header, check_services, check_metadata, include)


def require(ok, why):
    if not ok:
        raise ValueError(why)


def verify(stream, records):
    attrs, seen, files = {}, set(), []
    records["/"] = ["5", 0o755, 0, 0, {"security.selinux": b"u:object_r:rootfs:s0\0".hex()}, 0, None, ""]
    for raw in stream:
        if raw == b"#\n":
            break
        path, kind, tail = raw.decode().rstrip("\n").split(" ", 2)
        require(path in records, f"extra {path}")
        row = records[path]
        if kind == "x":
            key, _, value = tail.partition("=")
            require(value.startswith("0t"), f"xattr encoding {path}")
            value = re.sub(rb"\\([0-7]{3})", lambda m: bytes([int(m[1], 8)]), value[2:].encode())
            require(key not in attrs[path], f"duplicate {key} on {path}")
            attrs[path][key] = value.hex()
            continue
        require(path not in seen, f"duplicate {path}")
        attrs[path] = {}
        seen.add(path)
        stamp, mode, uid, gid, *other = tail.split(" ")
        # SquashFS reports every symlink as 0777. Its target controls access.
        if kind == "S":
            row[1] = 0o777
        require(int(stamp) == EPOCH and [dict(R="0", S="2", D="5")[kind], int(mode, 8),
                                       int(uid), int(gid)] == row[:4], f"metadata {path}")
        if kind == "S":
            require(other == [row[7]], f"link {path}")
        if kind == "R":
            require(int(other[0]) == row[5], f"size {path}")
            files.append((path, int(other[1])))
    require(seen == set(records), f"absent entries {set(records)-seen}")
    for path, row in records.items():
        require(attrs[path] == row[4], f"xattrs {path}")
    require(stream.readline() == b"# START OF DATA - DO NOT MODIFY\n" and stream.readline() == b"#\n",
            "invalid pseudo header")
    offset = 0
    for path, stored_offset in files:
        require(offset == stored_offset, f"bad offset {path}")
        size, wanted = records[path][5:7]
        h = hashlib.sha256()
        apex = io.BytesIO() if path.endswith(".apex") else None
        require(0 <= size <= 96*MIB, f"unexpected file size {path}")
        while size:
            block = stream.read(min(MIB, size))
            require(block, f"truncated {path}")
            if size == records[path][5] and (path in BPF_OBJECTS or path in SERVICE_BINS):
                check_service_header(path, block)
            size -= len(block)
            offset += len(block)
            h.update(block)
            if apex is not None:
                apex.write(block)
        require(h.hexdigest() == wanted, f"hash {path}")
        if apex is not None:
            with zipfile.ZipFile(apex) as z:
                payload = z.getinfo("apex_payload.img")
                require(payload.compress_type == zipfile.ZIP_STORED, f"compressed APEX {path}")
                apex.seek(payload.header_offset+26)
                offset_in_apex = payload.header_offset+30+sum(struct.unpack("<HH", apex.read(4)))
                require(offset_in_apex == 4096 and 0 < payload.file_size <= 96*MIB, f"layout {path}")
                apex.seek(offset_in_apex+1024+56)
                require(apex.read(2) == b"\x53\xef", f"inner filesystem {path}")
    require(not stream.read(1), "extra data")
    print(f"verified {len(seen)} entries, {len(files)} files, {offset} bytes, "
          f"{sum(len(x) for x in attrs.values())} extended attributes")


def main():
    cli = argparse.ArgumentParser(description=__doc__)
    cli.add_argument("image", type=Path)
    cli.add_argument("--unsquashfs", default="unsquashfs")
    cli.add_argument("--services", action="store_true", help="require the full service tools and BPF objects")
    cli.add_argument("--metadata", action="store_true", help="add the signed Lineage module index for Activity Manager")
    args = cli.parse_args()
    if args.metadata and not args.services:
        cli.error("--metadata requires --services")
    records = json.loads(args.image.with_suffix(".json").read_text())
    probe = args.image.name == "probe.sqfs"
    if args.services:
        require(not probe, "the probe is the same with or without services")
        check_services(records)
        if args.metadata:
            check_metadata(records)
    with args.image.open("rb") as f:
        data = f.read(96)
    magic, count, stamp, block, _, comp, _, _, _, major, minor = struct.unpack_from("<5I6H", data)
    require((magic, count, stamp, block, comp, major, minor) ==
            (0x73717368, len(records)+1, EPOCH, 131072, 1, 4, 0), "unexpected SquashFS superblock")
    for p in records:
        require(include(p, probe, args.services, args.metadata) or (not probe and p == "vendor/build.prop"), "unexpected path " + p)
    require("system/bin/bootstrap/linker64" in records and
            "system/apex/com.android.runtime.apex" in records, "missing runtime")
    if not probe:
        required = ["system/bin/app_process64", "system/framework/services.jar", "system/framework/framework.jar",
                    "system/priv-app/SettingsProvider/SettingsProvider.apk", "system/framework/framework-res.apk"]
        require(all(x in records for x in required), "missing framework component")
        require(sum(p.endswith(".apex") for p in records) == 32, "APEX count")
    with subprocess.Popen([args.unsquashfs, "-processors", "2", "-pf", "-", args.image],
                          stdout=subprocess.PIPE) as task:
        with task.stdout:
            verify(task.stdout, records)
        require(task.wait() == 0, "unsquashfs read failure")


if __name__ == "__main__":
    main()
