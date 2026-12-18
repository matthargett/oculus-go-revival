#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""Check a single archived Pacific bind-only boot without printing other messages."""
import argparse
from pathlib import Path
import re
import runpy

check_console = runpy.run_path(str(Path(__file__).resolve().parents[1] /
                                   "check-result.py"))["check_console"]
MESSAGE = "pacific-bind: MM5 rx=16396 tasha_rx4 matched=1 register_rc=-125 instantiated=0"


def result(text):
    reply = check_console(text)
    found = re.findall(r"pacific-bind: [^\r\n]+", text)
    if found != [MESSAGE]:
        raise ValueError("expected two links bound and registration cancelled")
    if not (text.index("pacific-lab: adsp online samples=20 crashes=0") <
            text.index(MESSAGE) < text.index("pacific-lab: " + reply)):
        raise ValueError("binding outside the confirmed online interval")
    if "WARNING: CPU:" in text or "BUG:" in text:
        raise ValueError("kernel warning or bug in saved console, inspect manually")
    return MESSAGE


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("console", type=Path)
    try:
        print(result(parser.parse_args().console.read_text(errors="replace")))
    except ValueError as err:
        raise SystemExit(str(err))
