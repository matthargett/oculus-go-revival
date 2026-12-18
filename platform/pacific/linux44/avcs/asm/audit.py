#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""Check the one-shot diagnostic's direct external dependencies."""
import argparse
from pathlib import Path
import subprocess

EXPECTED = set("""
    __stack_chk_fail __stack_chk_guard apr_get_q6_state complete
    kernel_kobj memchr_inv memset of_device_is_available of_device_is_compatible
    of_find_node_opts_by_path of_property_match_string of_property_read_string
    printk q6asm_audio_client_alloc q6asm_audio_client_buf_alloc_contiguous
    q6asm_audio_client_buf_free_contiguous q6asm_audio_client_free q6asm_cmd
    q6asm_is_cpu_buf_avail q6asm_media_format_block_multi_ch_pcm_v3
    q6asm_open_write_v3 q6asm_run q6asm_write q6core_is_adsp_ready
    scnprintf strcmp sysfs_create_file_ns wait_for_completion_timeout
""".split())


MEMORY = (EXPECTED - {"q6asm_open_write_v3", "q6asm_media_format_block_multi_ch_pcm_v3"}) | {
    "q6asm_open_read_write_v2", "q6asm_media_format_block_multi_ch_pcm_v2",
    "q6asm_enc_cfg_blk_pcm_v2", "q6asm_read_v2"}


def check(names, memory=False):
    if names != (MEMORY if memory else EXPECTED):
        raise ValueError("diagnostic imports changed, review added and removed calls")


def audit(tools, query, memory=False):
    obj = query / "pacific-avcs.o"
    undefined = subprocess.check_output([tools / "llvm-nm", "-u", obj],text=True)
    check({line.split()[-1] for line in undefined.splitlines()}, memory)
    print("ASM diagnostic imports match the reviewed set")


if __name__ == "__main__":
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument("cc", type=Path)
    p.add_argument("query", type=Path)
    p.add_argument("--memory",action="store_true")
    a = p.parse_args()
    audit(a.cc.absolute().parent, a.query, a.memory)
