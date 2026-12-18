#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""Stream a private, inert arm64 framework tree from verified Sailfish images."""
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

from dissect.extfs import ExtFS

# PartitionInfo hashes in the signed 20240317 Sailfish LineageOS 21 OTA.
SYSTEM = "b4670e5dbfa5149f3ce92e9c9a548925b43ffc66dbc7e607b00b6771f3134d47"
VENDOR = "d408ea897d13b191f671cf65422e734b884e042e4e1bedddaa92ff7279b05b21"
EPOCH = 1710659644
MIB = 1 << 20
ROOTS = set("acct apex bin config data data_mirror dev etc linkerconfig mnt odm proc product storage sys system system_ext vendor".split())
BIN = set("""
am apexd app_process app_process64 atrace audioserver bootstrap boringssl_self_test64
cmd credstore device_config dumpsys gatekeeperd getprop gpuservice hwservicemanager
idmap2 idmap2d ime input installd keystore2 linker64 lmkd logcat logd logwrapper
mediaextractor mediametrics netd odsign pm screencap service servicemanager
settings sh surfaceflinger toolbox toybox wm
""".split())
# Only these paths are added to the full image by --services.
SERVICE_BINS = {"system/bin/" + name for name in
                "bpfloader dnsmasq ip iptables ndc sensorservice storaged tc".split()}
SERVICE_LINKS = {"system/bin/" + name for name in
                 "ip6tables ip6tables-restore ip6tables-save iptables-restore iptables-save".split()}
BPF_DIR = "system/etc/bpf"
BPF_OBJECTS = {BPF_DIR + "/" + name for name in
               "bpfRingbufProg.o fuseMedia.o gpuMem.o gpuWork.o timeInState.o".split()}
SERVICE_PATHS = SERVICE_BINS | SERVICE_LINKS | BPF_OBJECTS | {BPF_DIR}
EXT_APPS = set("LineageSettingsProvider LineageParts Settings SystemUI TrebuchetQuickStep".split())
PRIV = set("""
BlockedNumberProvider CalendarProvider ContactsProvider CredentialManager DocumentsUI
DownloadProvider DownloadProviderUi ExternalStorageProvider FusedLocation InputDevices
IntentResolver LocalTransport MediaProviderLegacy NetworkStack NetworkStackNext PackageInstaller
ProxyHandler SettingsProvider Shell SoundPicker StatementService TelephonyProvider
UserDictionaryProvider VpnDialogs
""".split())
APPS = set("BasicDreams CertInstaller CompanionDeviceManager ExtShared HTMLViewer KeyChain PacProcessor".split())
PROBE = {"system/bin/bootstrap/linker64", "system/apex/com.android.runtime.apex",
         "system/bin/linker64", "apex", "dev", "proc", "sys", "data", "linkerconfig"}
DROP = re.compile(r"(^|/)(?:fstab[^/]*|init|bootctrl[^/]*|libboot_control[^/]*|"
                  r"android\.hardware\.boot[@.-][^/]*|libupdate_engine[^/]*|otacerts\.zip|"
                  r"[^/]*(?:setupwizard|\.updater|provisioning)[^/]*|[^/]*\.(?:rc|sh))$", re.I)


MODULE_PARENT = "system/product/app"
MODULE_DIR = MODULE_PARENT + "/ModuleMetadata"
MODULE_APK = MODULE_DIR + "/ModuleMetadata.apk"
MODULE_SHA = "f0ffbd3630f11218eb86787e4951d9ad43251e3db185b14dae53e13cd440df69"


def check_metadata(records):
    for name in (MODULE_PARENT, MODULE_DIR):
        if records.get(name, [None])[0] != "5":
            raise ValueError("missing module directory " + name)
    row = records.get(MODULE_APK)
    if not row or row[0] != "0" or row[5:7] != [8615, MODULE_SHA]:
        raise ValueError("wrong Sailfish module metadata APK")


def include(path, probe, services=False, metadata=False):
    pieces = path.split("/")
    if any(x in {"", ".", "..", "firmware", "recovery", "postinstall"} for x in pieces):
        return False
    if probe:
        return path in PROBE or any(n.startswith(path + "/") for n in PROBE)
    if path in {MODULE_PARENT, MODULE_DIR, MODULE_APK}:
        return services and metadata
    if path in SERVICE_PATHS:
        return services
    if DROP.search(path) or path.startswith(BPF_DIR + "/") or "arm" in pieces:
        return False
    if path in ROOTS:
        return True
    if not path.startswith("system/"):
        return False
    a = pieces
    area = a[1]
    if area == "bin":
        return len(a) == 2 or (len(a) == 3 and a[2] in BIN) or path == "system/bin/bootstrap/linker64"
    if area == "product":
        return len(a) == 2 or a[2] in {"etc", "fonts", "framework", "lib64", "overlay", "usr"}
    if area == "system_ext":
        return (len(a) == 2 or a[2] in {"etc", "lib64", "usr"} or
                (a[2] == "priv-app" and (len(a) == 3 or a[3] in EXT_APPS)))
    if area in {"app", "priv-app"}:
        return len(a) == 2 or a[2] in (APPS if area == "app" else PRIV)
    return area in {"apex", "build.prop", "etc", "fonts", "framework", "lib64", "usr", "vendor"}


def digest(stream):
    h = hashlib.sha256()
    for block in iter(lambda: stream.read(MIB), b''):
        h.update(block)
    return h.hexdigest()


def verified(stream, expected):
    if not stat.S_ISREG(os.fstat(stream.fileno()).st_mode) or digest(stream) != expected:
        raise ValueError("image does not match the signed Sailfish 20240317 payload")
    stream.seek(0)
    return ExtFS(stream)


def entries(parent, probe, base="", services=False, metadata=False):
    for name, node in sorted(parent.listdir().items()):
        if name in {".", ".."}:
            continue
        if not re.fullmatch(r"[A-Za-z0-9_@+,.:=()~\[\]-]+", name):
            raise ValueError(f"bad component {name!r}")
        path = base + name
        if include(path, probe, services, metadata):
            yield path, node
            if node.filetype == stat.S_IFDIR:
                yield from entries(node, probe, path + "/", services, metadata)


def properties(src, vendor):
    # No vendor init or donor boot-control settings. Keep only build and
    # runtime metadata, narrowing ABI declarations to the staged binaries.
    kept = []
    for line in src.decode().splitlines():
        key, _, value = line.partition("=")
        if vendor:
            if key not in {"ro.product.first_api_level", "ro.apex.updatable", "ro.vndk.version"} and not key.startswith("dalvik.vm."):
                continue
        elif not key.startswith(("ro.", "dalvik.vm.", "pm.dexopt.")):
            continue
        if key.startswith(("ro.product.ab_ota", "ro.boot.", "ro.ota.", "ro.recovery.", "ro.hardware.", "ro.zygote",
                           "dalvik.vm.isa.arm.")):
            continue
        if key.endswith("cpu.abilist"):
            value = "arm64-v8a"
        if key.endswith("cpu.abilist32"):
            value = ""
        kept.append(key + "=" + value)
    if vendor:
        kept += ["ro.zygote=zygote64", "ro.vendor.product.cpu.abilist=arm64-v8a",
                 "ro.vendor.product.cpu.abilist64=arm64-v8a", "ro.vendor.product.cpu.abilist32="]
    return ("\n".join(kept)+"\n").encode()


def check_service_header(path, data):
    # Little-endian ELF64. Only the five named eBPF files may be ET_REL
    # for EM_BPF. The service programs must be arm64 PIE executables.
    expected = b"\x01\0\xf7\0" if path in BPF_OBJECTS else b"\x03\0\xb7\0"
    if (len(data) < 64 or data[:7] != b"\x7fELF\x02\x01\x01" or
            data[16:20] != expected or data[52:54] != b"\x40\0"):
        raise ValueError(f"unexpected service ELF header {path}")


def check_services(records):
    missing = SERVICE_PATHS - records.keys()
    if missing:
        raise ValueError(f"missing service paths {sorted(missing)}")
    for path in SERVICE_PATHS:
        row = records[path]
        if path == BPF_DIR:
            valid = row[0] == "5"
        elif path in SERVICE_LINKS:
            valid = row[0] == "2" and row[7] == "iptables"
        else:
            valid = row[0] == "0" and row[5] >= 64
        if not valid:
            raise ValueError(f"wrong service entry {path}")


def transfer(tar, path, n):
    info = tarfile.TarInfo(path)
    info.mtime = EPOCH
    info.mode = stat.S_IMODE(n.inode.i_mode)
    info.uid = n.inode.i_uid | (n.inode.i_uid_high << 16)
    info.gid = n.inode.i_gid | (n.inode.i_gid_high << 16)
    attrs = {}
    for a in n.xattr:
        if a.name not in {"security.selinux", "security.capability"}:
            raise ValueError("unexpected xattr " + a.name)
        attrs[a.name] = a.value.hex()
        info.pax_headers["LIBARCHIVE.xattr." + a.name] = base64.b64encode(a.value).decode().rstrip("=")
    if "security.selinux" not in attrs:
        raise ValueError(f"missing label {path}")
    stream = None
    content = None
    if n.filetype == stat.S_IFDIR:
        info.type = tarfile.DIRTYPE
    elif n.filetype == stat.S_IFLNK:
        vdex = path.startswith("system/framework/arm64/") and n.link == "../" + Path(path).name and n.link.endswith(".vdex")
        if not vdex and (".." in n.link.split("/") or not re.fullmatch(r"[a-zA-Z0-9/._+-]+", n.link)):
            raise ValueError("unexpected link " + path)
        info.type, info.linkname = tarfile.SYMTYPE, n.link
    elif n.filetype == stat.S_IFREG:
        if n.size > 96 * MIB:
            raise ValueError(f"unbounded entry {path}")
        data = n.open().read()
        if len(data) != n.size:
            raise ValueError(f"short read {path}")
        if path in {"system/build.prop", "vendor/build.prop"}:
            data = properties(data, path.startswith("vendor/"))
        if path in BPF_OBJECTS or path in SERVICE_BINS:
            check_service_header(path, data)
        elif data.startswith(b"\x7fELF") and (data[4:6] != b"\x02\x01" or data[18:20] != b"\xb7\0"):
            raise ValueError(f"unexpected ELF architecture {path}")
        if data.startswith(b"#!") and path.split("/")[-1] not in BIN:
            raise ValueError(f"unexpected script {path}")
        info.size = len(data)
        content = hashlib.sha256(data).hexdigest()
        stream = io.BytesIO(data)
    else:
        raise ValueError(f"unsafe nonregular node {path}")
    tar.addfile(info, stream)
    return [info.type.decode(), info.mode, info.uid, info.gid, attrs, info.size, content, info.linkname]


def build(system, vendor, out, tool, probe, services=False, metadata=False):
    command = [tool, "-b", "128K", "-comp", "gzip", "-processors", "3", "-mem", "128M",
               "-no-duplicates", "-no-fragments", "-no-sparse", "-Xcompression-level", "3",
               "-numeric-owner", "-repro-time", str(EPOCH), "-root-uid", "0", "-root-gid", "0",
               "-root-mode", "0755", "-p", r"/ x security.selinux=0tu:object_r:rootfs:s0\000",
               "-no-progress", "-exit-on-error", "-xattrs", out]
    manifest = {}
    with subprocess.Popen(command, stdin=subprocess.PIPE) as task:
        try:
            with task.stdin, tarfile.open(fileobj=task.stdin, mode="w|", format=tarfile.PAX_FORMAT) as t:
                for path, node in entries(system.get("/"), probe, services=services, metadata=metadata):
                    manifest[path] = transfer(t, path, node)
                if not probe:
                    manifest["vendor/build.prop"] = transfer(t, "vendor/build.prop", vendor.get("/build.prop"))
        except Exception:
            task.terminate()
            raise
        if task.wait():
            raise RuntimeError("sqfstar failed")
    if services and not probe:
        check_services(manifest)
        if metadata:
            check_metadata(manifest)
    if out.stat().st_size > 700 * MIB:
        raise ValueError("image exceeds RAM staging budget")
    print(out.name, "entries", len(manifest), "bytes", out.stat().st_size, flush=True)
    return manifest


def main():
    cli = argparse.ArgumentParser(description=__doc__)
    cli.add_argument("system", type=Path)
    cli.add_argument("vendor", type=Path)
    cli.add_argument("out", type=Path, help="new private directory")
    cli.add_argument("--sqfstar", default="sqfstar")
    mode = cli.add_mutually_exclusive_group()
    mode.add_argument("--services", action="store_true", help="include the service tools and five BPF objects")
    mode.add_argument("--probe-only", action="store_true", help="package only the mount test")
    cli.add_argument("--metadata", action="store_true", help="add the signed Lineage module index for Activity Manager")
    args = cli.parse_args()
    if args.metadata and not args.services:
        cli.error("--metadata requires --services")
    os.umask(0o077)
    with args.system.open("rb") as f, args.vendor.open("rb") as v:
        system, vendor = verified(f, SYSTEM), verified(v, VENDOR)
        args.out.mkdir()
        for name in (("probe",) if args.probe_only else ("probe", "framework")):
            with tempfile.TemporaryDirectory(dir=args.out) as td:
                image = Path(td) / (name + ".sqfs")
                records = build(system, vendor, image, args.sqfstar, name == "probe", args.services, args.metadata)
                with image.open("rb") as reader:
                    fingerprint = digest(reader)
                (args.out / (name + ".json")).write_text(json.dumps(records, sort_keys=True, indent=1))
                image.rename(args.out / image.name)
                print(fingerprint, image.name, flush=True)


if __name__ == "__main__":
    main()
