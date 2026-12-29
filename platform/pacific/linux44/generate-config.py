#!/usr/bin/env python3
"""Derive Pacific's board configuration from the pinned m1s1 Android baseline."""
from pathlib import Path
import re, sys

configs = Path(sys.argv[1]) / 'arch/arm64/configs'
base = (configs / 'm1s1_defconfig').read_text().splitlines()
choices = dict.fromkeys("""
PACIFIC_BOARD SQUASHFS SQUASHFS_XATTR SQUASHFS_ZLIB BUILD_ARM64_APPENDED_DTB_IMAGE KERNEL_GZIP STAGING MISCFIFO
OCULUS_MINISENSOR_SPI OCULUS_LIS2MDL_I2C
OF OF_GPIO SPI SYSFS I2C SPI_QUP
I2C_MSM_V2 PINCTRL_MSM8996 HIDRAW INPUT_UINPUT BPF_SYSCALL CGROUP_BPF BPF_JIT
MEMBARRIER QCOM_PRESERVE_MEM BT_HCIUART BT_HCIUART_H4 HID_SONY
""".split(), 'y')
choices.update(dict.fromkeys("""
QCOM_DLOAD_MODE LOCALVERSION_AUTO BUILD_ARM64_DT_OVERLAY KERNEL_LZ4 INPUT_TOUCHSCREEN NANOHUB
NANOHUB_SPI MISCFIFO_SAMPLE TYPEC_FUSB302 TYPEC_TCPM TYPEC FPR_FPC NFC_PN551 PROC_CMDLINE_APPEND_ANDROID_FORCE_NORMAL_BOOT
SONY_FF
""".split(), 'n'))
choices.update(QCA_CLD_WLAN='m', LOCALVERSION='"-pacific"',
    BUILD_ARM64_APPENDED_DTB_IMAGE_NAMES='"qcom/oculus-pacific-v1.0 qcom/oculus-pacific-v1.1"')
lines = []
seen = set()
for line in base:
    m = re.match(r'(?:# *)?CONFIG_(\w+)', line)
    if m:
        key = m.group(1)
        if 'HTC' in key:
            choices[key] = 'n'
        if key in choices:
            continue
    if line not in seen:
        lines.append(line)
        seen.add(line)
for key, val in choices.items():
    lines.append(f'# CONFIG_{key} is not set' if val == 'n' else f'CONFIG_{key}={val}')
(configs / 'pacific_defconfig').write_text('\n'.join(lines) + '\n')
