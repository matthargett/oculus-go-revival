#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""Check one RAM boot's pstore console without echoing other log data."""
from pathlib import Path
import argparse
import re

def check_console(text):
    if re.search(r"Kernel panic|Unable to handle kernel|Internal error: Oops|worker deadline", text):
        raise ValueError("fault or deadline in console")
    markers = re.findall(r'pacific-lab: ([^\r\n]*)', text)
    replies = [m for m in markers if m.startswith("adsp AVCS_GET_STATE=")]
    ok = ("adsp AVCS_GET_STATE=1 modules=static", "adsp AVCS_GET_STATE=5 modules=all")
    if len(replies) != 1 or replies[0] not in ok:
        raise ValueError("no unique, confirmed AVCS ready response")
    expected = ("adsp after request=ONLINE", "adsp online samples=20 crashes=0",
                replies[0], "adsp AVCS rc=0", "adsp released=OFFLINE",
                "adsp rc=0", "worker exit 0")
    selected = [m for m in markers if m.startswith(("adsp ", "worker exit ")) and
                not m.startswith("adsp initial=")]
    if tuple(selected) != expected:
        raise ValueError("incomplete ADSP lifecycle or failed cleanup")
    return replies[0]

if __name__ == "__main__":
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument("console", type=Path)
    try:
        print(check_console(p.parse_args().console.read_text(errors="replace")))
    except ValueError as e:
        raise SystemExit(str(e))
