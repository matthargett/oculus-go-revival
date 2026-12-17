"""Inspect a read-only Pacific snapshot and optional local evidence. Output JSON on stdout."""
import argparse
import json
import re
import struct
import zlib
from pathlib import Path

import boot

OPTIONS = set("""
ARM64 PACIFIC_BOARD OCULUS_MINISENSOR_SPI OCULUS_LIS2MDL_I2C MSM_KGSL QCOM_KGSL FB_MSM_MDSS
ION_MSM ANDROID_BINDER_IPC ANDROID_BINDER_DEVICES ANDROID_BINDERFS BPF BPF_SYSCALL BPF_JIT
CGROUP_BPF NET_CLS_BPF NET_ACT_BPF NETFILTER_XT_MATCH_BPF SYNC SYNC_FILE SECCOMP_FILTER
SECURITY_SELINUX DM_VERITY HID HID_GENERIC HID_SONY SONY_FF HID_PLAYSTATION PLAYSTATION_FF
HIDRAW UHID BT_HIDP INPUT_FF_MEMLESS INPUT_UINPUT
""".split())


def config(text):
    result = {}
    for line in text.splitlines():
        m = re.fullmatch(r"(?:# )?CONFIG_(\w+)(?:=(.*)| is not set)", line)
        if m and m[1] in OPTIONS:
            result[m[1]] = m[2] or "n"
    return result


def snapshot(text):
    lines = text.splitlines()
    if not lines or lines[0] != "schema=pacific-1" or lines[-1] != "end=pacific-1":
        raise ValueError("incomplete snapshot")
    values = dict(line.split("=", 1) for line in lines if "=" in line and not line.startswith("CONFIG_"))
    if values.get("ro.hardware") != "pacific" or values.get("arch") != "aarch64":
        raise ValueError("unexpected hardware or architecture")
    return values


def kernel(path, defconfig):
    def read(p):
        return (path / p).read_text()

    version = [re.search(r"^" + key + r"\s*=\s*(\d+)\s*$", read("Makefile"), re.M)[1]
               for key in ("VERSION", "PATCHLEVEL", "SUBLEVEL")]
    uinput = read("drivers/input/misc/uinput.c")
    hid = read("drivers/hid/hid-sony.c")
    ids = read("drivers/hid/hid-ids.h")
    known = re.findall(r"^#define\s+(USB_DEVICE_ID_SONY_\w+)\s+(0x[\da-fA-F]+)", ids, re.M)
    panel_paths = ("drivers/video/msm/mdss/mdss_dsi_panel.c", "drivers/video/fbdev/msm/mdss_dsi_panel.c")
    panel = next((read(s) for s in panel_paths if (path / s).exists()), "")
    return {
        "version": ".".join(version),
        "defconfig_explicit_only": config(read("arch/arm64/configs/" + defconfig)),
        "sony_table_product_ids": sorted(v for k, v in known if k in hid),
        "playstation_source": (path / "drivers/hid/hid-playstation.c").is_file(),
        "ff_flush_hook": "dev->flush = uinput_dev_flush" in uinput,
        "legacy_request_done": "uinput_request_done(udev, request)" in uinput,
        "pacific_backlight": "oculus,bklt-duty-cycle-numerator" in panel and "CONFIG_PACIFIC_BOARD" in panel,
        "oculus_sensor_driver": (path / "drivers/staging/oculus/minisensor-core.c").is_file(),
    }


def report(snapshot_text, kconfig=""):
    values = snapshot(snapshot_text)
    flags = config(kconfig)
    flags.update(config(snapshot_text))
    findings = []
    if flags.get("BPF_SYSCALL") == "n":
        findings.append("BPF_SYSCALL disabled. Android 14 BpfLoader's map operation needs a kernel port.")
    if flags.get("HID_SONY") == "n":
        findings.append("HID_SONY disabled. Inspect physical pad event codes and the matching key layout.")
    if values.get("/dev/hwbinder") != "visible":
        findings.append("No visible hwbinder. Check binder contexts before importing HIDL services.")
    if values.get("mounted./vendor") != "yes":
        findings.append("No separate /vendor mount seen. Build a Pacific-specific partition plan.")
    if values.get("selinux") != "Enforcing":
        findings.append("Enforcing was not observed. Repeat integration tests under release policy.")
    parts = {k[8:]: int(v) * 512 for k, v in values.items() if k.startswith("sectors.")}
    return {"observation": values, "partition_bytes": parts, "config": flags, "review": findings}


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("snapshot", type=Path)
    parser.add_argument("--config", type=Path, help="optional plain text running .config")
    parser.add_argument("--boot", type=Path, help="optional local unmodified boot image")
    parser.add_argument("--pacific", type=Path, help="Go kernel checkout")
    parser.add_argument("--marlin", type=Path, help="LineageOS 21 Pixel kernel checkout")
    args = parser.parse_args()
    try:
        data = report(args.snapshot.read_text(), args.config.read_text() if args.config else "")
        if args.boot:
            data["boot"] = boot.inspect(args.boot)
            model = data["observation"].get("/proc/device-tree/model")
            data["observed_model_in_boot"] = any(t["model"] == model for t in data["boot"]["trees"]) if model else None
        if args.pacific:
            data["pacific"] = kernel(args.pacific, "pacific_defconfig")
        if args.marlin:
            data["marlin"] = kernel(args.marlin, "m1s1_defconfig")
    except (OSError, ValueError, struct.error, zlib.error) as ex:
        parser.error(str(ex))
    print(json.dumps(data, indent=2, sort_keys=True))
