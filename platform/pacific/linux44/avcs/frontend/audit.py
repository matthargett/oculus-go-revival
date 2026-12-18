#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""Check the closed stream callback and private RAM image's new kernel object."""
from pathlib import Path
import argparse
import re
import subprocess

EXPECTED = set("""
__root_device_register __stack_chk_fail __stack_chk_guard apr_get_q6_state kernel_kobj
of_device_is_available of_device_is_compatible of_find_node_opts_by_path of_find_property
of_property_match_string of_property_read_string of_property_read_u32_array printk
q6core_is_adsp_ready root_device_unregister scnprintf snd_soc_dai_is_dummy
snd_soc_register_card snd_soc_unregister_card strcmp sysfs_create_file_ns
""".split())


def audit(tools, query):
    obj = query / "pacific-avcs.o"
    imports = subprocess.check_output([tools / "llvm-nm", "-u", obj], text=True)
    if {s.split()[-1] for s in imports.splitlines()} != EXPECTED:
        raise ValueError("unexpected registration probe imports")
    data = obj.read_bytes()
    if any(x not in data for x in (b"MultiMedia5\0", b"snd-soc-dummy-dai\0", b"MM_DL5\0",
                                    b"MM_UL5\0", b"PacificFE\0", b"pacific-fe: MM5")):
        raise ValueError("missing required FE identity")
    if any(x in data for x in (b"tasha", b"SLIMBUS", b"msm-pcm-routing", b"Lineout", b"SPK")):
        raise ValueError("unexpected physical endpoint")
    for path in (obj, query / "vmlinux"):
        text = subprocess.check_output([tools / "llvm-objdump", "-d",
                                       "--disassemble-symbols=pacific_refuse_stream", path], text=True)
        words = re.findall(r"^\s*[0-9a-f]+:\s+([0-9a-f]{8})\s+", text, re.M)
        if words != ["12800000", "d65f03c0"]:
            raise ValueError("unexpected stream callback")
    print("Expected frontend only, startup always returns -EPERM in object and vmlinux")


if __name__ == "__main__":
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument("cc", type=Path)
    p.add_argument("query", type=Path)
    a = p.parse_args()
    audit(a.cc.absolute().parent, a.query)
