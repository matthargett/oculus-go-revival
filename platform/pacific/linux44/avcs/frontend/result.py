#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""Validate one saved console and omit unrelated kernel log content."""
import argparse
from pathlib import Path
import re
import runpy

check_console = runpy.run_path(str(Path(__file__).resolve().parents[1] /
                                   "check-result.py"))["check_console"]


def result(text):
    reply = check_console(text)
    records = re.findall(r"pacific-fe: [^\r\n]+", text)
    if len(records) != 1 or not re.fullmatch(
            r"pacific-fe: MM5 register=0 ready=1 controls=[1-9][0-9]* unregister=0 instantiated=0",
            records[0]):
        raise ValueError("expected one MM5 registration, unopened playback PCM and teardown")
    if not (text.index("pacific-lab: adsp online samples=20 crashes=0") <
            text.index(records[0]) < text.index("pacific-lab: " + reply)):
        raise ValueError("registration outside the confirmed online interval")
    active = text[text.index("pacific-lab: adsp after request=ONLINE"):]
    if re.search(r"WARNING: CPU:|BUG:", text) or re.search(
            r"Call trace:|ASoC: (?:no source|no sink|failed|Failed)", active):
        raise ValueError("kernel or ASoC diagnostics in saved console, inspect privately")
    return records[0]


if __name__ == "__main__":
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument("console", type=Path)
    try:
        print(result(p.parse_args().console.read_text(errors="replace")))
    except ValueError as e:
        raise SystemExit(str(e))
