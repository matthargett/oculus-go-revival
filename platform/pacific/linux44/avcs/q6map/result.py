#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""Check one archived ADSP RAM boot with disconnected MM5 and Q6 16396."""
import argparse
from pathlib import Path
import re
import runpy

check_console = runpy.run_path(str(Path(__file__).resolve().parents[1] /
                                   "check-result.py"))["check_console"]
EXPECTED = ("pacific-map: MM5 rx=16396 register=0 controls=43 zero=0 set=0 "
            "match146_147=0 idle=1 unregister=0 released=1 instantiated=0")


def result(text):
    reply = check_console(text)
    if re.findall(r"pacific-map: [^\r\n]+", text) != [EXPECTED]:
        raise ValueError("expected two idle PCMs, 42 MM5 controls plus one drift control, "
                         "only the slot pair changed, no remaining Q6 data or card")
    if not (text.index("pacific-lab: adsp online samples=20 crashes=0") <
            text.index(EXPECTED) < text.index("pacific-lab: " + reply)):
        raise ValueError("channel map outside the confirmed online interval")
    active = text[text.index("pacific-lab: adsp after request=ONLINE"):]
    if re.search(r"WARNING: CPU:|BUG:", text) or re.search(
            r"Call trace:|ASoC: (?:no source|no sink|failed|Failed)|"
            r"msm_dai_q6.*(?:failed|error)|stop pseudo port", active):
        raise ValueError("kernel, ASoC or endpoint diagnostics in console, inspect privately")
    return EXPECTED


if __name__ == "__main__":
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument("console", type=Path)
    try:
        print(result(p.parse_args().console.read_text(errors="replace")))
    except ValueError as err:
        raise SystemExit(str(err))
