#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""Check trusted LLVM output for the pinned AArch64 bind-only diagnostic."""
import argparse
from pathlib import Path
import re
import subprocess


def check_return(text):
    instructions = re.findall(r"^\s*[0-9a-f]+:\s+([0-9a-f]{8})\s+([^\n]+)", text, re.M)
    words = [word for word, _ in instructions]
    # mov w0,#-125 and ret. No other return may skip cancellation.
    if words[-2:] != ["12800f80", "d65f03c0"] or words.count("d65f03c0") != 1:
        raise ValueError("unexpected cancellation path, check the compiler and callback")


def audit(tools, query):
    obj = query / "pacific-avcs.o"
    for path in (obj, query / "vmlinux"):
        assembly = subprocess.check_output([
            tools / "llvm-objdump", "-d",
            "--disassemble-symbols=pacific_stop_before_components", path], text=True)
        check_return(assembly)
    undefined = subprocess.check_output([tools / "llvm-nm", "-u", obj],text=True)
    allowed = set("""
        __root_device_register __stack_chk_fail __stack_chk_guard
        apr_get_q6_state kernel_kobj of_device_is_available
        of_device_is_compatible of_find_node_opts_by_path of_property_match_string
        of_property_read_string of_property_read_u32_array printk q6core_is_adsp_ready
        root_device_unregister scnprintf snd_soc_register_card strcmp sysfs_create_file_ns
    """.split())
    if {line.split()[-1] for line in undefined.splitlines()} != allowed:
        raise ValueError("bind-only object symbol set changed, review the build")
    print("Expected imports and unconditional -ECANCELED return in object and vmlinux")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("cc", type=Path)
    parser.add_argument("query", type=Path)
    args = parser.parse_args()
    audit(args.cc.absolute().parent, args.query)
