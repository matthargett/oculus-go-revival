#!/usr/bin/env python3
"""Produce an offline v0 RAM diagnostic. Never invoke fastboot or touch a partition."""
import argparse
import gzip
from hashlib import sha1
from pathlib import Path
import struct
import subprocess
import tempfile

from check import check, require, tree

PAGE = 4096
# Header v0 address fields on the factory image. The 64-bit loader actually
# starts the kernel at 0x80080000 and the observed initrd at 0x82200000.
GEOMETRY = (0x80008000, 0x81000000, 0x80f00000, 0x80000100)
CMD = (b"androidboot.hardware=pacific lpm_levels.sleep_disabled=1 "
       b"cma=32M@0-0xffffffff rdinit=/init panic=5 ro")
# Keep SPMI, PON, PSCI, ramoops, clock, thermal, reset and memory reservations.
# Disable hardware requiring board calibration, firmware or persistent storage.
ISOLATE = set("""
qcom,ufshc qcom,ufs-phy-qmp-14nm qcom,sdhci-msm qcom,pci-msm
qcom,qpnp-smbcharger qcom,qpnp-fg qcom,qpnp-labibb-regulator qcom,qpnp-wled
qcom,mdss_mdp qcom,mdss-dsi qcom,mdss-dsi-ctrl qcom,mdss_wb qcom,mdss_rotator
qcom,mdss-fb qcom,kgsl-3d0 oculus,minisensor oculus,lis2mdl
qcom,cnss qcom,pil-tz-generic qcom,pil-q6v55-mss qcom,android-usb
qcom,dwc-usb3-msm snps,dwc3 qcom,usb-bam-msm qcom,usb-ssphy-qmp-v2
qcom,qusb2phy qcom,usb-audio-qmi-dev qcom,usb-dbm-1p5
qcom,msm8996-asoc-snd-tasha
""".split())
REQUIRED = set("""
qcom,ufshc qcom,sdhci-msm qcom,pci-msm qcom,qpnp-smbcharger qcom,qpnp-fg
qcom,mdss_mdp qcom,mdss-dsi qcom,qpnp-labibb-regulator qcom,qpnp-wled
qcom,kgsl-3d0 qcom,dwc-usb3-msm oculus,minisensor
""".split())


DISPLAY = set("""
qcom,qpnp-labibb-regulator qcom,qpnp-wled qcom,mdss_mdp qcom,mdss-dsi
qcom,mdss-dsi-ctrl qcom,mdss-fb
""".split())


def isolated(data, dtc, framebuffer=False, lab=None):
    nodes = tree(data)
    require("oculus,enable-staged-charging" not in nodes["/"], "charger opt-in present")
    found, changes = set(), []
    for path, node in nodes.items():
        compat = node.get("compatible", b"").decode().split("\0")
        matches = ISOLATE.intersection(compat)
        if matches:
            found.update(matches)
            if (lab and lab.retain(path, matches)) or (framebuffer and matches <= DISPLAY):
                continue
            node["status"] = b"disabled\0"
            changes.append('&{' + path + '} { status = "disabled"; };\n')
    require(REQUIRED <= found, f"missing nodes {REQUIRED - found}")
    if getattr(lab, "pacific_usb", False):
        # The charger stays isolated. Removing extcon altogether would
        # request host mode on this driver. Keep a vacant connector.
        path = "/soc/ssusb@6a00000"
        require(len(nodes[path]["extcon"]) == 4, "unexpected Pacific extcon")
        nodes[path]["extcon"] = bytes(4)
        changes.append('&{' + path + '} { extcon = <0>; };\n')
    if getattr(getattr(lab, "args", None), "composer", False):
        # Pacific's long vertical blanking pushes a single full-width
        # source pipe past the clock ceiling. Request one per DSI link.
        path = "/soc/qcom,mdss_mdp@900000"
        key = "qcom,max-pipe-width"
        require(framebuffer and nodes[path].get(key) == (2560).to_bytes(4, "big")
                and "qcom,mdss-has-source-split" in nodes[path],
                "unexpected Pacific source pipe configuration")
        nodes[path][key] = (720).to_bytes(4, "big")
        changes.append('&{' + path + '} { qcom,max-pipe-width = <720>; };\n')
    for binding, count in (("qcom,pshold", 1), ("qcom,qpnp-power-on", 2),
                           ("qcom,msm-imem-restart_reason", 1), ("ramoops", 1)):
        active = [n for n in nodes.values() if binding.encode() in n.get("compatible", b"").split(b"\0")
                  and n.get("status", b"ok\0") in (b"ok\0", b"okay\0")]
        require(len(active) == count, "missing restart or log binding " + binding)
    def convert(src, dst, blob):
        return subprocess.run([dtc, "-q", "-I", src, "-O", dst, "-"],
                              input=blob, stdout=subprocess.PIPE, check=True).stdout
    source = convert("dtb", "dts", data)
    updated = convert("dts", "dtb", source + "".join(changes).encode())
    require(tree(updated) == nodes, "a property other than isolated status changed")
    require(len(updated) < 2 << 20, "oversized FDT")
    return updated


def initrd(out, cc, framebuffer=False):
    with tempfile.TemporaryDirectory() as folder:
        path = Path(folder)
        source = Path(__file__).resolve().with_name("init-probe.c")
        subprocess.run([cc, "-Os", "-ffreestanding", "-fno-stack-protector",
                        "-nostdlib", "-static", "-Wl,-e,_start", "-Wl,--build-id=none",
                        "-Werror", "-Wall", "-Wextra", f"-DCHECK_FB={int(framebuffer)}", source, "-o", path / "init"], check=True)
        elf = (path / "init").read_bytes()
        require(elf[:6] == b"\x7fELF\x02\x01" and elf[16:20] == b"\x02\x00\xb7\x00", "ARM64 executable required")
        require(b"pacific-probe:" in elf and len(elf) < 65536, "unexpected init")
        phoff, = struct.unpack_from("<Q", elf, 32)
        entsize, count = struct.unpack_from("<HH", elf, 54)
        for i in range(count):
            kind, = struct.unpack_from("<I", elf, phoff + entsize * i)
            require(kind not in (2, 3), "init must be static")
        (path / "spec").write_text(
            "dir /sys 0755 0 0\n"
            "dir /dev 0755 0 0\n"
            "nod /dev/console 0600 0 0 c 5 1\n"
            "nod /dev/kmsg 0600 0 0 c 1 11\n"
            "file /init init 0755 0 0\n")
        cpio = subprocess.check_output([out / "usr/gen_init_cpio", "-t", "0", "spec"], cwd=path)
        require(elf in cpio and b"TRAILER!!!" in cpio, "bad cpio")
        return gzip.compress(cpio, mtime=0)


def padded(data):
    return data + bytes(-len(data) % PAGE)


def package(kernel, ramdisk, os_version, cmd=CMD):
    k, r, s, t = GEOMETRY
    hdr = struct.pack("<8s10I", b"ANDROID!", len(kernel), k, len(ramdisk), r, 0, s,
                      t, PAGE, 0, os_version)
    hdr += bytes(16) + cmd.ljust(512, b"\0")
    ident = sha1()
    for block in (kernel, ramdisk, b""):
        ident.update(block)
        ident.update(struct.pack("<I", len(block)))
    return padded(hdr + ident.digest()) + padded(kernel) + padded(ramdisk)


def build(out, cc, backup, dest, framebuffer=False, lab=None):
    check(out, False)
    with backup.open("rb") as stream:
        stock = stream.read(PAGE)
    fields = struct.unpack_from("<8s10I", stock)
    require(fields[0] == b"ANDROID!" and fields[5] == 0 and fields[8:10] == (PAGE, 0)
            and (fields[2], fields[4], fields[6], fields[7]) == GEOMETRY
            and stock[64:576].startswith(b"androidboot.hardware=pacific "),
            "expected original Pacific v0 geometry")
    config = (out / ".config").read_text().splitlines()
    for line in ("CONFIG_INITRAMFS_IGNORE_SKIP_FLAG=y", 'CONFIG_INITRAMFS_SOURCE=""',
                 "CONFIG_BINFMT_ELF=y", 'CONFIG_CMDLINE=""'):
        require(line in config, line)
    boot = out / "arch/arm64/boot"
    with (boot / "Image").open("rb") as stream:
        offset, size = struct.unpack_from("<QQ", stream.read(64), 8)
    require(offset == 0x80000 and size >= (boot / "Image").stat().st_size, "ARM64 span")
    # Leave the 2 MiB immediately preceding the observed initrd for LK's FDT.
    require(offset + size <= 0x2000000, "kernel BSS may overlap relocated tags")
    trees = [isolated((boot / f"dts/qcom/oculus-pacific-v1.{i}.dtb").read_bytes(),
                      out / "scripts/dtc/dtc", framebuffer, lab) for i in range(2)]
    kernel = (boot / "Image.gz").read_bytes() + b"".join(trees)
    ramdisk = initrd(out, cc, framebuffer) if lab is None else lab.ramdisk(out, cc)
    require(len(kernel) < 0xff8000, "kernel outside probe limits")
    if lab is not None and (getattr(lab, "pacific_usb", False) or lab.args.native or lab.args.adsp):
        from native_lab import check_span
        check_span(trees, len(ramdisk))
    else:
        require(len(ramdisk) < (65536 if lab is None else 1024 * 1024), "payload outside probe limits")
    image = package(kernel, ramdisk, fields[10], getattr(lab, "cmdline", CMD))
    with dest.open("xb") as stream:
        stream.write(image)
    print(f"Unsigned diagnostic {len(image)} bytes, physical kernel end {0x80000000+offset+size:#x}")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("out", type=Path)
    parser.add_argument("cc", type=Path, help="absolute path to NDK aarch64-linux-android25-clang")
    parser.add_argument("backup", type=Path, help="original boot backup, header read only")
    parser.add_argument("dest", type=Path, help="new diagnostic output file")
    parser.add_argument("--framebuffer", action="store_true",
                        help="retain MDSS and panel rails and read fb0 status from sysfs")
    args = parser.parse_args()
    build(args.out.resolve(), args.cc.absolute(),
          args.backup, args.dest, args.framebuffer)
