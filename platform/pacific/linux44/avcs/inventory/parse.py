#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""Validate and reassemble ASoC list fragments from the isolated AVCS lab."""
import argparse
from pathlib import Path
import re
import runpy

check_console = runpy.run_path(str(Path(__file__).resolve().parents[1] /
                                   "check-result.py"))["check_console"]


def parse(text):
    reply = check_console(text)
    markers = re.findall(r"pacific-lab: ([^\n\r]*)", text)
    begin = markers.index(reply) + 1
    end = markers.index("adsp AVCS rc=0")
    lines = [m[5:] for m in markers if m.startswith("asoc ")]
    if markers[begin:end] != ["asoc " + line for line in lines]:
        raise ValueError("ASoC inventory outside AVCS window")
    if lines.count("inventory rc=0") != 1 or not lines or lines[-1] != "inventory rc=0":
        raise ValueError("inventory incomplete")
    result = {}
    pos = 0
    for kind in ("dais", "codecs", "platforms"):
        h = re.fullmatch(kind + r" count=(\d+) bytes=(\d+)", lines[pos])
        if not h:
            raise ValueError("missing ASoC list header for " + kind)
        count, size = map(int, h.groups())
        pos += 1
        if not 0 < size < (16384 if kind == "dais" else 4096) or count < 1:
            raise ValueError("empty or possibly truncated ASoC list")
        data = ""
        for offset in range(0, size, 300):
            prefix = f"{kind} offset={offset} names="
            if pos >= len(lines) or not lines[pos].startswith(prefix):
                raise ValueError("fragment lost from " + kind)
            chunk = lines[pos][len(prefix):]
            if len(chunk) != min(300, size-offset):
                raise ValueError("short fragment in " + kind)
            data += chunk
            pos += 1
        if data.count("|") != count or not data.endswith("|"):
            raise ValueError("ASoC list count mismatch")
        result[kind] = data[:-1].split("|")
    if pos != len(lines)-1:
        raise ValueError("unexpected ASoC message")
    return result


if __name__ == "__main__":
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument("console", type=Path)
    try:
        lists = parse(p.parse_args().console.read_text(errors="replace"))
    except ValueError as e:
        raise SystemExit(str(e))
    for kind, entries in lists.items():
        print(f"{kind} ({len(entries)})", " ".join(entries))
