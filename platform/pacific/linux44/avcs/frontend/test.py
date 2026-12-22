#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""Exercise result validation with a synthetic private worker transcript."""
from result import result

LINE = "pacific-fe: MM5 register=0 ready=1 controls=5 unregister=0 instantiated=0"
TEXT = """pacific-lab: adsp after request=ONLINE
pacific-lab: adsp online samples=20 crashes=0
%s
pacific-lab: adsp AVCS_GET_STATE=1 modules=static
pacific-lab: adsp AVCS rc=0
pacific-lab: adsp released=OFFLINE
pacific-lab: adsp rc=0
pacific-lab: worker exit 0
""" % LINE
if result(TEXT) != LINE:
    raise SystemExit("missing valid result")
for bad in (TEXT.replace(LINE, ""), TEXT+TEXT, TEXT+LINE, TEXT+"BUG:",
            TEXT+"Call trace:", TEXT+"ASoC: no source widget",
            TEXT.replace("register=0", "register=-1"), TEXT.replace("ready=1","ready=0"),
            TEXT.replace("controls=5","controls=0"), TEXT.replace("instantiated=0","instantiated=1"),
            TEXT.replace("OFFLINE","ONLINE"), LINE+"\n"+TEXT.replace(LINE,"")):
    try:
        result(bad)
    except ValueError:
        continue
    raise SystemExit("accepted invalid result")
print("PASS positive fixture, rejected twelve invalid transcripts")
