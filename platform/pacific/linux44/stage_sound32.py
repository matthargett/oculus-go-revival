#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""Build the private, software-only ODM audio companion from signed LineageOS 21 partitions."""
import argparse
import base64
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
from stage_display import apex, Metadata, RUNTIME, VNDK
from stage_framework import SYSTEM, VENDOR, EPOCH, verified, transfer
from check_framework import require, verify

SERVICE = "bin/hw/android.hardware.audio.service.m1s1"
HAL = ["lib/hw/" + name + ".so" for name in
       ("android.hardware.audio@5.0-impl", "android.hardware.audio.effect@5.0-impl",
        "audio.primary.default", "audio.r_submix.default")]


def arm32(data):
    return (len(data) >= 52 and data[:7] == b"\x7fELF\x01\x01\x01" and
            data[16:20] == b"\x03\0\x28\0")


def closure(system, vendor, framework, readelf):
    runtime = apex(system, RUNTIME, framework)
    vndk = apex(system, VNDK, framework)
    linker = runtime.get("/bin/linker").open().read()
    require(arm32(linker), "32-bit linker absent")
    available = {}
    for fs, src, target in [(vendor, "/lib", "lib"), (vndk, "/lib", VNDK + "/lib"),
                            (system, "/system/lib", "system/lib"), (runtime, "/lib/bionic", RUNTIME + "/lib/bionic")]:
        for name, n in fs.get(src).listdir().items():
            if n.filetype == stat.S_IFREG and name.endswith(".so"):
                available.setdefault(name, (target + "/" + name, n))
    waiting = [(p, vendor.get("/" + p)) for p in [SERVICE] + HAL]
    graph, entries = {}, {}
    while waiting:
        p, n = waiting.pop()
        if p in graph:
            continue
        data = n.open().read()
        require(arm32(data), "not an arm32 DSO or PIE " + p)
        table = subprocess.check_output([readelf, "-d", "-"], input=data).decode()
        graph[p] = []
        for name in re.findall(r"NEEDED.+?\[(.*?)\]", table):
            require(name in available, "unresolved " + name + " for " + p)
            graph[p].append(available[name][0])
            waiting.append(available[name])
        if not p.startswith("apex/"):
            entries[p] = n
    return graph, entries


def manifest(node):
    src = ET.fromstring(node.open().read())
    require(src.tag == "manifest" and src.get("type") == "device", "not a device manifest")
    out = ET.Element("manifest", src.attrib)
    wanted = {"android.hardware.audio":"@5.0::IDevicesFactory/default",
            "android.hardware.audio.effect":"@5.0::IEffectsFactory/default"}
    for hal in src.findall("hal"):
        name = hal.findtext("name")
        if name in wanted:
            require(hal.get("format") == "hidl" and hal.findtext("transport") == "hwbinder"
                    and [e.text for e in hal.findall("fqname")] == [wanted.pop(name)], "audio VINTF")
            out.append(hal)
    require(not wanted, "missing audio HIDL service")
    ET.indent(out, "    ")
    return Metadata(node, ET.tostring(out) + b"\n")


def policy(node):
    # The stock default HAL consumes playback and produces silence. Use only
    # its logical PCM endpoints and the Android remote submix, never the phone HAL.
    root = ET.fromstring(node.open().read())
    require(root.tag == "audioPolicyConfiguration", "not an audio policy")
    m = root.find("modules/module[@name='primary']")
    require(m is not None and m.get("halVersion") == "2.0", "donor primary module")
    for section, attr, keep in [
            ("attachedDevices", None, {"Speaker", "Built-In Mic"}),
            ("mixPorts", "name", {"primary output", "primary input"}),
            ("devicePorts", "tagName", {"Speaker", "Built-In Mic"}),
            ("routes", "sink", {"Speaker", "primary input"})]:
        part = m.find(section)
        for child in list(part):
            name = child.get(attr) if attr else child.text
            if name not in keep:
                part.remove(child)
        require(len(part) == len(keep), section)
    m.find("routes/route[@sink='Speaker']").set("sources", "primary output")
    m.find("routes/route[@sink='primary input']").set("sources", "Built-In Mic")
    m.find("mixPorts/mixPort[@name='primary output']").set("flags", "AUDIO_OUTPUT_FLAG_PRIMARY")
    m.find("mixPorts/mixPort[@name='primary input']/profile").attrib.update(
        format="AUDIO_FORMAT_PCM_16_BIT", samplingRates="48000", channelMasks="AUDIO_CHANNEL_IN_MONO")
    root.find("globalConfiguration").set("speaker_drc_enabled", "false")
    for child in list(root.find("modules")):
        if child is not m and child.get("href") != "r_submix_audio_policy_configuration.xml":
            root.find("modules").remove(child)
    includes = {n.get("href") for n in root.iter("{http://www.w3.org/2001/XInclude}include")}
    require(includes == {"r_submix_audio_policy_configuration.xml", "audio_policy_volumes_drc.xml",
                         "default_volume_tables.xml"}, "unexpected policy includes")
    ET.register_namespace("xi", "http://www.w3.org/2001/XInclude")
    ET.indent(root, "    ")
    return Metadata(node, ET.tostring(root) + b"\n")


def transfer_arm(tar, path, n):
    # This is deliberately separate from the arm64-only framework validator.
    require(n.filetype == stat.S_IFREG and 64 <= n.size <= 4*1024**2, path)
    data = n.open().read()
    require(arm32(data) and len(data) == n.size, path)
    info = tarfile.TarInfo(path)
    info.size = n.size
    info.mtime = EPOCH
    info.mode = stat.S_IMODE(n.inode.i_mode)
    info.uid = n.inode.i_uid | n.inode.i_uid_high << 16
    info.gid = n.inode.i_gid | n.inode.i_gid_high << 16
    require(info.mode == (0o755 if path == SERVICE else 0o644), "unexpected mode " + path)
    attrs = {}
    for a in n.xattr:
        require(a.name == "security.selinux", "unexpected xattr " + path)
        attrs[a.name] = a.value.hex()
        info.pax_headers["LIBARCHIVE.xattr." + a.name] = base64.b64encode(a.value).decode().rstrip("=")
    require(len(attrs) == 1, "missing label " + path)
    tar.addfile(info, io.BytesIO(data))
    return ["0", info.mode, info.uid, info.gid, attrs, info.size, hashlib.sha256(data).hexdigest(), ""]


def stage(system, vendor, framework, readelf, image):
    graph, entries = closure(system, vendor, framework, readelf)
    require(len(graph) == 40 and len(entries) == 20, "unexpected dependency closure")
    require({p for p in entries if p.startswith("lib/hw/")} == set(HAL), "unexpected HAL")
    for p in ["lib", "lib/hw", "bin", "bin/hw", "etc", "etc/vintf"]:
        entries[p] = vendor.get("/" + p)
    for p in ["system", "system/lib", "system/bin", "system/bin/linker"]:
        entries[p] = system.get("/" + p)
    require(entries["system/bin/linker"].link == "/apex/com.android.runtime/bin/linker", "linker")
    entries["etc/vintf/manifest.xml"] = manifest(vendor.get("/etc/vintf/manifest.xml"))
    # The 64-bit audio policy reader looks in /vendor/etc. Bind this tree
    # there while restoring the existing graphics VINTF and SELinux directories.
    for p in ["", "/vintf", "/selinux"]:
        entries["policy" + p] = vendor.get("/etc" + p)
    for p in ["r_submix_audio_policy_configuration.xml", "default_volume_tables.xml", "audio_policy_volumes_drc.xml"]:
        entries["policy/" + p] = vendor.get("/etc/" + p)
    entries["policy/audio_policy_configuration.xml"] = policy(vendor.get("/etc/audio_policy_configuration.xml"))
    entries["policy/audio_effects.xml"] = Metadata(vendor.get("/etc/audio_effects.xml"),
        b'<audio_effects_conf version="2.0" xmlns="http://schemas.android.com/audio/audio_effects_conf/v2_0">\n'
        b'    <libraries/>\n    <effects/>\n</audio_effects_conf>\n')
    args = ["sqfstar", "-b", "128K", "-comp", "gzip", "-processors", "2", "-mem", "64M",
          "-no-duplicates", "-no-fragments", "-no-sparse", "-Xcompression-level", "3",
          "-numeric-owner", "-repro-time", str(EPOCH), "-root-uid", "0", "-root-gid", "0",
          "-root-mode", "0755", "-p", r"/ x security.selinux=0tu:object_r:rootfs:s0\000",
          "-no-progress", "-exit-on-error", "-xattrs", image]
    records = {}
    with subprocess.Popen(args, stdin=subprocess.PIPE) as task:
        with task.stdin, tarfile.open(fileobj=task.stdin, mode="w|", format=tarfile.PAX_FORMAT) as t:
            for path, n in sorted(entries.items()):
                row = (transfer_arm if path in graph else transfer)(t, path, n)
                require(row[2] == 0 and row[1] & 0o6022 == 0 and "security.capability" not in row[4], path)
                require(row[0] in {"0", "5"} or path == "system/bin/linker", path)
                records[path] = row
        require(task.wait() == 0, "sqfstar failed")
    require(image.stat().st_size < 4*1024**2, "unexpected image size")
    with subprocess.Popen(["unsquashfs", "-processors", "2", "-pf", "-", image], stdout=subprocess.PIPE) as task:
        with task.stdout:
            verify(task.stdout, {k:list(r) for k, r in records.items()})
        require(task.wait() == 0, "readback failed")
    return graph, records


def main():
    cli = argparse.ArgumentParser(description=__doc__)
    for name in ["system", "vendor", "framework", "out"]:
        cli.add_argument(name, type=Path)
    cli.add_argument("--readelf", default="llvm-readelf")
    args = cli.parse_args()
    os.umask(0o077)
    with args.system.open("rb") as f, args.vendor.open("rb") as v:
        system, vendor = verified(f, SYSTEM), verified(v, VENDOR)
        args.out.mkdir()
        with tempfile.TemporaryDirectory(dir=args.out) as td:
            image = Path(td)/"sound32.sqfs"
            graph, records = stage(system, vendor, json.loads(args.framework.read_text()), args.readelf, image)
            (args.out/"dependencies.json").write_text(json.dumps(graph, sort_keys=True, indent=1) + "\n")
            (args.out/"sound32.json").write_text(json.dumps(records, sort_keys=True, indent=1) + "\n")
            print(hashlib.sha256(image.read_bytes()).hexdigest(), image.stat().st_size, image.name)
            image.rename(args.out/image.name)


if __name__ == "__main__":
    main()
