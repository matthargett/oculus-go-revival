#!/usr/bin/env python3
"""Inspect trusted Pacific Kbuild outputs. No devices or device identifiers required."""
import argparse
from pathlib import Path
import struct
import zlib


def require(ok, reason):
    if not ok:
        raise ValueError(reason)


def tree(data):
    """Decode FDT v17 without depending on host dtc's text formatting."""
    magic, size, start, names, _, version, _, _, ns, nb = struct.unpack_from(">10I", data)
    require(magic == 0xd00dfeed and version == 17 and
            max(names + ns, start + nb) <= size == len(data), "invalid DTB header")
    strings = data[names:names + ns]
    body = data[start:start + nb]
    stack, nodes = [], {}
    i = 0
    while i < nb:
        tag, = struct.unpack_from(">I", body, i)
        i += 4
        if tag == 1:
            end = body.index(0, i)
            stack.append(body[i:end].decode())
            path = "/".join(stack) or "/"
            require(path not in nodes, "duplicate FDT node")
            nodes[path] = {}
            i = end + 1
        elif tag == 2 and stack:
            stack.pop()
        elif tag == 3 and stack:
            length, off = struct.unpack_from(">II", body, i)
            i += 8
            name = strings[off:strings.index(0, off)].decode()
            node = nodes["/".join(stack) or "/"]
            require(name not in node and i + length <= nb, "invalid FDT property")
            node[name] = body[i:i + length]
            i += length
        elif tag == 9 and not stack:
            return nodes
        elif tag != 4:
            raise ValueError("unexpected FDT token")
        i = (i + 3) & ~3
    raise ValueError("missing FDT end marker")


def cells(*nums):
    return struct.pack(f">{len(nums)}I", *nums)


def board(data, evt):
    t = tree(data)
    root = t["/"]
    model = "Oculus Pacific " + ("EVT" if evt else "CNC")
    require(root["model"] == model.encode() + b"\0", "wrong board order")
    require(root["qcom,msm-id"] == (cells(312, 0x10001) if evt else cells(291, 0x30001)),
            "SoC mismatch")
    require(root["qcom,board-id"] == cells(1, 0, 0x1000001, 0) and
            root["qcom,pmic-id"] == cells(0x20009, 0x10013, 0, 0), "board or PMIC mismatch")
    vdd = t["/soc/qcom,msm-thermal/qcom,vdd-apps-rstr"]
    require(vdd["qcom,max-freq-level"] == cells(1209600 if evt else 1190400), "VDD limit")
    ufs = t["/soc/ufshc@624000"]
    require(ufs["compatible"] == b"qcom,ufshc\0" and ufs["status"] in (b"ok\0", b"okay\0")
            and "non-removable" in ufs, "UFS binding")
    heap = t["/soc/qcom,ion/qcom,ion-heap@30"]
    dma = t["/reserved-memory/oculus_dma_region"]
    require(heap["reg"] == cells(30) and heap["qcom,ion-heap-type"] == b"DMA\0" and
            heap["memory-region"] == dma["phandle"] and "reusable" in dma and
            dma["size"] == cells(0, 2 << 20) and dma["alignment"] == cells(0, 1 << 20),
            "Oculus ION heap")
    ram = t["/ramoops"]
    region = t["/reserved-memory/pstore_reserve_mem_region@0"]
    require(ram["memory-region"] == region["phandle"] and
            region["reg"] == cells(0, 0x9ff00000, 0, 0x100000) and
            all(ram[k + "-size"] == cells(0x20000)
                for k in ("record", "pmsg", "console", "ftrace")), "pstore geometry")
    for name in ("nt57860", "nt36860"):
        rates = {n["qcom,mdss-dsi-panel-framerate"] for n in t.values()
                 if name.encode() in n.get("qcom,mdss-dsi-panel-name", b"")
                 and "oculus,bklt-duty-cycle-numerator" in n}
        require({cells(60), cells(72)} <= rates, f"{name} 60/72 Hz")
    spi = {"lsm6dsl@0"}
    if evt:
        pmic = "/soc/qcom,spmi@400f000/qcom,pm8994@0"
        dsi = t["/soc/qcom,mdss_dsi@0/qcom,mdss_dsi_ctrl0@994000"]
        require("qcom,platform-enable-gpio" not in dsi and
                t[pmic + "/mpps/mpp@a400"]["status"] == b"disabled\0" and
                t[pmic + "/gpios/gpio@ca00"]["status"] in (b"ok\0", b"okay\0") and
                dsi["qcom,platform-dcdc-gpio"] == t[pmic + "/gpios"]["phandle"] + cells(11, 0),
                "EVT must use GPIO11 with MPP5 disabled and unreferenced")
        spi.update(("bmi055-accel@1", "bmi055-gyro@2"))
        require(t["/soc/i2c@75ba000/lis2mdl@1e"]["compatible"] == b"oculus,lis2mdl\0",
                "missing magnetometer")
    for name in spi:
        require(t["/soc/spi@7579000/" + name]["compatible"] == b"oculus,minisensor\0", name)
    print(model, "board checks passed")


def check(out, dtbs_only):
    boot = out / "arch/arm64/boot"
    trees = [(boot / f"dts/qcom/oculus-pacific-v1.{i}.dtb").read_bytes() for i in range(2)]
    for i, data in enumerate(trees):
        board(data, i == 1)
    if dtbs_only:
        return
    cfg = set((out / ".config").read_text().splitlines())
    required = """PACIFIC_BOARD ARCH_MSM8996 ARM64_4K_PAGES SCSI_UFS_QCOM SCSI_UFS_QCOM_ICE
        BLK_DEV_INITRD RD_GZIP BPF_SYSCALL BPF_JIT CGROUP_BPF MEMBARRIER
        ANDROID_BINDER_IPC MODULE_SIG_FORCE MODVERSIONS PSTORE PSTORE_RAM PSTORE_CONSOLE
        QCOM_PRESERVE_MEM USB_CONFIGFS_F_FS QCOM_KGSL FB_MSM_MDSS INPUT_UINPUT HIDRAW
        MISCFIFO OCULUS_MINISENSOR_SPI OCULUS_LIS2MDL_I2C UHID HID_SONY IKCONFIG_PROC"""
    for flag in required.split():
        require(f"CONFIG_{flag}=y" in cfg, flag)
    for flag in "HTC_BATT NANOHUB TYPEC_FUSB302 FPR_FPC QCOM_DLOAD_MODE SONY_FF".split():
        require(f"CONFIG_{flag}=y" not in cfg, flag)
    require('CONFIG_ANDROID_BINDER_DEVICES="binder,hwbinder,vndbinder"' in cfg, "binder")
    image = (boot / "Image.gz-dtb").read_bytes()
    dec = zlib.decompressobj(31)
    raw = dec.decompress(image, 128 << 20)
    require("CONFIG_QCA_CLD_WLAN=m" in cfg, "WLAN must be a separate module")
    require(image == (boot / "Image.gz").read_bytes() + b"".join(trees), "stale gzip")
    require(dec.eof and dec.unused_data == b"".join(trees), "appended DTB order or contents")
    require(raw[56:60] == b"ARM\x64" and raw == (boot / "Image").read_bytes(), "ARM64 Image")
    require(b"Linux version 4.4.302-pacific" in raw, "kernel release")
    start = raw.find(b"IKCFG_ST") + 8
    end = raw.find(b"IKCFG_ED", start)
    require(8 <= start < end and
            set(zlib.decompress(raw[start:end], 31).decode().splitlines()) == cfg,
            "Image built from another .config")
    print(f"ARM64 Image {len(raw)} bytes, Image.gz-dtb {len(image)} bytes, config passed")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("out", type=Path)
    parser.add_argument("--dtbs-only", action="store_true")
    args = parser.parse_args()
    check(args.out, args.dtbs_only)
