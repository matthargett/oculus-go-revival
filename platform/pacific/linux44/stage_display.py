#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""Build an inert read-only guest vendor subtree for an arm64 HIDL display experiment."""
import argparse
import hashlib
import io
import json
import os
from pathlib import Path
import re
import stat
import subprocess
import tarfile
import tempfile
from xml.etree import ElementTree as ET
import zipfile

from dissect.extfs import ExtFS
from stage_framework import EPOCH, SYSTEM, VENDOR, digest, transfer, verified
from check_framework import require, verify

SERVICE = ["bin/hw/android.hardware.graphics.allocator@2.0-service",
           "bin/hw/android.hardware.graphics.composer@2.1-service"]
PLUGINS = ["lib64/hw/android.hardware.graphics.allocator@2.0-impl.so",
           "lib64/hw/android.hardware.graphics.mapper@2.0-impl-2.1.so",
           "lib64/hw/gralloc.msm8996.so", "lib64/hw/hwcomposer.msm8996.so",
           "lib64/libadreno_utils.so"]
GPU = ["lib64/egl/libEGL_adreno.so", "lib64/egl/libGLESv1_CM_adreno.so",
       "lib64/egl/libGLESv2_adreno.so", "lib64/egl/eglSubDriverAndroid.so",
       "lib64/hw/vulkan.msm8996.so"]
HEALTH = "bin/hw/android.hardware.health@2.0-service.marlin"
VNDK = "apex/com.android.vndk.current"
RUNTIME = "apex/com.android.runtime"

def apex(system, name, framework):
    path = "system/" + name + ".apex"
    data = system.get("/" + path).open().read()
    require(hashlib.sha256(data).hexdigest() == framework[path][6], path)
    with zipfile.ZipFile(io.BytesIO(data)) as z:
        return ExtFS(io.BytesIO(z.read("apex_payload.img")))

def closure(system, vendor, framework, readelf, gpu, composer=False, health=False):
    vndk = apex(system, VNDK, framework)
    runtime = apex(system, RUNTIME, framework)
    available = {}
    for fs, path, base in [(vendor, "/lib64", "vendor"), (vendor, "/lib64/egl", "vendor"),
                           (vndk, "/lib64", VNDK),
                           (system, "/system/lib64", ""),
                           (runtime, "/lib64/bionic", RUNTIME)]:
        for name, n in fs.get(path).listdir().items():
            if n.filetype != stat.S_IFREG or not name.endswith(".so"):
                continue
            p = (base + path + "/" + name).lstrip("/")
            if not base and p not in framework:
                continue
            available.setdefault(name, (p, n))
    waiting = [("vendor/" + p, vendor.get("/" + p)) for p in SERVICE + PLUGINS + (GPU if gpu else [])]
    if composer:
        waiting.append(("vendor/bin/vndservicemanager", vendor.get("/bin/vndservicemanager")))
    if health:
        waiting.append(("vendor/" + HEALTH, vendor.get("/" + HEALTH)))
    graph, entries = {}, {}
    while waiting:
        path, n = waiting.pop()
        if path in graph:
            continue
        data = n.open().read()
        require(data.startswith(b"\x7fELF\x02\x01") and data[18:20] == b"\xb7\0", path)
        if path.startswith("system/"):
            require(hashlib.sha256(data).hexdigest() == framework[path][6], path)
        table = subprocess.check_output([readelf, "-d", "-"], input=data).decode()
        needed = re.findall(r"NEEDED.+?\[(.*?)\]", table)
        graph[path] = []
        for name in needed:
            require(name in available, f"missing {name} needed by {path}")
            graph[path].append(available[name][0])
            waiting.append(available[name])
        if path.startswith("vendor/"):
            entries[path] = n
    return graph, entries

class Metadata:
    def __init__(self, original, data):
        self.inode, self.filetype, self.xattr = original.inode, original.filetype, original.xattr
        self.size, self.data = len(data), data

    def open(self):
        return io.BytesIO(self.data)

def display_manifest(n, health=False):
    source = ET.fromstring(n.open().read())
    manifest = ET.Element("manifest", source.attrib)
    allowed = {"android.hardware.graphics."+s for s in ("allocator", "mapper", "composer")}
    if health:
        allowed.add("android.hardware.health")
    for hal in source.findall("hal"):
        name = hal.findtext("name")
        if name not in allowed:
            continue
        if name == "android.hardware.health":
            require(hal.get("format") == "hidl" and hal.findtext("transport") == "hwbinder" and
                    hal.findtext("fqname") == "@2.0::IHealth/default", "unexpected health service")
        for fq in hal.findall("fqname"):
            if not fq.text.endswith("/default"):
                hal.remove(fq)
        if hal.findtext("transport") == "passthrough":
            hal.find("transport").set("arch", "64")
        manifest.append(hal)
    require(len(manifest) == len(allowed), "unexpected vendor manifest")
    ET.indent(manifest, "    ")
    return Metadata(n, ET.tostring(manifest)+b"\n")

def package(entries, image, framework):
    args = ["sqfstar", "-b", "128K", "-comp", "gzip", "-processors", "3", "-mem", "128M",
            "-no-duplicates", "-no-fragments", "-no-sparse", "-Xcompression-level", "3",
            "-numeric-owner", "-repro-time", str(EPOCH), "-root-uid", "0", "-root-gid", "0",
            "-root-mode", "0755", "-p", r"/ x security.selinux=0tu:object_r:rootfs:s0\000",
            "-no-progress", "-exit-on-error", "-xattrs", image]
    records = {}
    with subprocess.Popen(args, stdin=subprocess.PIPE) as task:
        with task.stdin, tarfile.open(fileobj=task.stdin, mode="w|", format=tarfile.PAX_FORMAT) as t:
            for path, n in sorted(entries.items()):
                row = transfer(t, path, n)
                require(row[0] in {"0", "5"} and row[2] == 0 and row[1] & 0o6022 == 0, path)
                require("security.capability" not in row[4], path)
                records[path] = row
        require(task.wait() == 0, "sqfstar failed")
    require(records["vendor/build.prop"] == framework["vendor/build.prop"], "different build.prop")
    require(image.stat().st_size < 16 * 1024**2, "staging budget")
    with subprocess.Popen(["unsquashfs", "-processors", "2", "-pf", "-", image], stdout=subprocess.PIPE) as task:
        with task.stdout:
            verify(task.stdout, dict(records))
        require(task.wait() == 0, "unsquashfs failed")
    return records

def main():
    cli = argparse.ArgumentParser(description=__doc__)
    for p in ("system", "vendor", "framework", "out"):
        cli.add_argument(p, type=Path)
    cli.add_argument("--readelf", default="llvm-readelf")
    mode = cli.add_mutually_exclusive_group()
    mode.add_argument("--composer", action="store_true", help="stage vendor Binder service manager for HWC")
    mode.add_argument("--allocator-only", action="store_true", help="rebuild the previous minimal display image")
    cli.add_argument("--health", action="store_true", help="include the vendor IHealth 2.0 HAL and --composer")
    a = cli.parse_args()
    if a.health:
        if a.allocator_only:
            cli.error("--health cannot be combined with --allocator-only")
        a.composer = True
    os.umask(0o077)
    framework = json.loads(a.framework.read_text())
    with a.system.open("rb") as f, a.vendor.open("rb") as v:
        system, vendor = verified(f, SYSTEM), verified(v, VENDOR)
        gpu = not a.allocator_only
        graph, entries = closure(system, vendor, framework, a.readelf, gpu, a.composer, a.health)
        counts = (24, 63) if a.composer else (23, 59) if gpu else (17, 52)
        if a.health:
            counts = (27, 66)
        require((len(entries), len(graph)) == counts, "unexpected dependency count")
        names = ["", "/bin", "/bin/hw", "/lib64", "/lib64/hw", "/etc", "/etc/vintf", "/build.prop"]
        if a.composer:
            names += ["/etc/selinux", "/etc/selinux/vndservice_contexts"]
        for name in names + (["/lib64/egl"] if gpu else []):
            entries["vendor" + name] = vendor.get(name or "/")
        entries["vendor/etc/vintf/manifest.xml"] = display_manifest(vendor.get("/etc/vintf/manifest.xml"), a.health)
        a.out.mkdir()
        with tempfile.TemporaryDirectory(dir=a.out) as td:
            image = Path(td)/"display.sqfs"
            records = package(entries, image, framework)
            (a.out/"display.json").write_text(json.dumps(records, sort_keys=True, indent=1)+"\n")
            (a.out/"dependencies.json").write_text(json.dumps(graph, sort_keys=True, indent=1)+"\n")
            with image.open("rb") as stream:
                print(digest(stream), image.stat().st_size, "display.sqfs")
            image.rename(a.out/image.name)

if __name__ == "__main__":
    main()
