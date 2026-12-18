#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""Check one archived ASM console, including all four returns and ADSP shutdown."""
import argparse
from pathlib import Path
import re
import runpy

check_console = runpy.run_path(str(Path(__file__).resolve().parents[1] /
                                   "check-result.py"))["check_console"]

EXPECTED = [
    "open low-latency PCM v3 rc=0",
    "format 48000 stereo s16le rc=0",
    "map 4096 rc=0",
    "run rc=0",
    *(f"silence slot={i} bytes=960 write_done_rc=0" for i in range(4)),
    "close rc=0",
    "returned=4 frames=960 result=0",
]


MEMORY = [
    "open memory PCM v2 rc=0",
    "input 48000 stereo s16le rc=0",
    "output 48000 stereo s16le rc=0",
    "run rc=0",
    "queue receive rc=0",
    "submit 3840 zero bytes rc=0",
    "submit EOS rc=0",
    "verified 3840 zero bytes at offset 0",
    "close rc=0",
    "write=1 read=1 status=0 bytes=3840 result=0",
]


def result(text, memory=False):
    reply = check_console(text)
    start = text.index("pacific-lab: adsp online samples=20 crashes=0")
    end = text.index("pacific-lab: " + reply)
    prefix = "pacific-ram-pcm: " if memory else "pacific-asm: "
    other = "pacific-asm: " if memory else "pacific-ram-pcm: "
    messages = list(re.finditer(prefix + r"([^\n\r]*)", text))
    if other in text or [m.group(1) for m in messages] != (MEMORY if memory else EXPECTED):
        raise ValueError("incomplete ASM setup, return or close")
    if not (start < messages[0].start() < messages[-1].end() < end):
        raise ValueError("ASM outside online window")
    # The contiguous buffer release wrapper may return zero after a nested
    # unmap error. Reject its error log as well as the summary on failures.
    if re.search(r"WARNING: CPU:|\bBUG:|Memory_unmap_regions failed|"
                 r"q6asm_\w+[^\n]*(?:fail|error|timeout|invalid|unexpected)|"
                 r"msm_audio_ion\w*[^\n]*(?:fail|error|invalid)", text, re.I):
        raise ValueError("kernel or buffer error in console, inspect manually")
    if memory:
        return "960 stereo PCM frames verified in host readback, ASM closed"
    return "Four zero PCM buffers returned, 960 stereo frames submitted, ASM closed"


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("console", type=Path)
    parser.add_argument("--memory",action="store_true")
    args = parser.parse_args()
    try:
        print(result(args.console.read_text(errors="replace"), args.memory))
    except ValueError as err:
        raise SystemExit(str(err))
