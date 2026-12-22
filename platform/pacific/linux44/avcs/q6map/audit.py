#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""Check FE/BE imports, stream rejection, map operation and kernel ABI."""
import argparse
from pathlib import Path
import re
import subprocess

EXPECTED = set("""
__root_device_register __stack_chk_fail __stack_chk_guard apr_get_q6_state
get_device kernel_kobj of_device_is_available of_device_is_compatible
of_find_node_opts_by_path of_find_property of_property_match_string
of_property_read_string of_property_read_u32_array pacific_q6_check_map printk
put_device q6core_is_adsp_ready root_device_unregister scnprintf snd_soc_dai_is_dummy
snd_soc_dai_set_channel_map snd_soc_register_card snd_soc_unregister_card
strcmp sysfs_create_file_ns
""".split())


def audit(tools, out, query):
    obj = query/"pacific-avcs.o"
    driver = query.parent/"msm-dai-q6-v2.o"

    def run(name, *args):
        return subprocess.check_output([tools/name, *args], text=True)

    def inspect(path, symbol):
        text = run("llvm-objdump", "-dr", "--disassemble-symbols="+symbol, path)
        words = re.findall(r"^\s*[0-9a-f]+:\s+([0-9a-f]{8})\s+", text, re.M)
        calls = re.findall(r"R_AARCH64_(?:CALL|JUMP)26\s+(\S+)", text)
        if not words:
            raise ValueError("missing " + symbol)
        return words, calls

    def crc(path):
        lines = run("llvm-nm", "-g", "--defined-only", path).splitlines()
        return {s.split()[-1]:s.split()[0] for s in lines if " __crc_" in s}

    imports = {s.split()[-1] for s in run("llvm-nm", "-u", obj).splitlines()}
    if imports != EXPECTED:
        raise ValueError("unexpected probe imports " + repr(imports ^ EXPECTED))
    data = obj.read_bytes()
    if any(x not in data for x in (b"MultiMedia5\0", b"snd-soc-dummy-dai\0", b"MM_DL5\0",
                                    b"MM_UL5\0", b"SLIMBUS_6_RX\0", b"PacificMap\0", b"pacific-map: MM5")):
        raise ValueError("missing expected identity")
    if any(x in data for x in (b"tasha", b"msm-pcm-routing", b"Lineout", b"SPK")):
        raise ValueError("unexpected hardware route")
    for path in (obj, query/"vmlinux"):
        size = [int(line.split()[1],16) for line in run("llvm-nm","-S",path).splitlines()
                if line.endswith(" pacific_no_stream")]
        # The linked kernel can add 4-byte zero padding between symbols.
        body = inspect(path, "pacific_no_stream")[0]
        if size != [8] or body[:2] != ["12800000","d65f03c0"] or any(int(x,16) for x in body[2:]):
            raise ValueError("stream rejection callback changed")
    setter = "msm_dai_q6_set_channel_map"
    if inspect(query.parent/"original.o", setter) != inspect(driver, setter):
        raise ValueError("channel setter code differs")
    _, calls = inspect(driver, "pacific_q6_check_map")
    if set(calls) != {"memset","bcmp","__stack_chk_fail"}:
        raise ValueError("unexpected checker call " + repr(calls))
    original = crc(out/"vmlinux")
    if len(original)<1000 or original != crc(query/"vmlinux"):
        raise ValueError("export CRCs changed")
    print("PASS private endpoints, refusal callback, unchanged setter and", len(original), "export CRCs")


if __name__ == "__main__":
    p = argparse.ArgumentParser(description=__doc__)
    for n in ("cc","out","query"):
        p.add_argument(n, type=Path)
    a = p.parse_args()
    audit(a.cc.absolute().parent, a.out, a.query)
