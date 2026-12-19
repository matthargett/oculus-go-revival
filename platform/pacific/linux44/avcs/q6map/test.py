#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""Exercise the actual setter, readback, idle checks and console validation on a host."""
import argparse
from hashlib import sha256
import os
from pathlib import Path
import re
import shlex
import subprocess
from tempfile import TemporaryDirectory
from build import HERE, SRC, patch
from result import result, EXPECTED


def function(source, start):
    pos = source.index(start)
    return source[pos:source.index("\n}", pos)+2]


def console_test():
    fixture = """pacific-lab: adsp after request=ONLINE
pacific-lab: adsp online samples=20 crashes=0
%s
pacific-lab: adsp AVCS_GET_STATE=1 modules=static
pacific-lab: adsp AVCS rc=0
pacific-lab: adsp released=OFFLINE
pacific-lab: adsp rc=0
pacific-lab: worker exit 0
"""
    text = fixture % EXPECTED
    if result(text) != EXPECTED:
        raise SystemExit("missing valid result")
    cases = [text.replace(EXPECTED, ""), text+text, text+EXPECTED, text+"BUG:",
             text+"Call trace:", text+"ASoC: no source widget", text+"stop pseudo port",
             text.replace("OFFLINE","ONLINE"), EXPECTED+"\n"+text.replace(EXPECTED,"")]
    for field in re.findall(r"\S+=\d+", EXPECTED):
        cases.append(fixture % EXPECTED.replace(field, field.split("=")[0]+"=-1"))
    for bad in cases:
        try:
            result(bad)
        except ValueError:
            continue
        raise SystemExit("invalid result accepted")
    print(f"PASS synthetic lifecycle, rejected {len(cases)} invalid transcripts", flush=True)


def main():
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument("tree", type=Path)
    p.add_argument("--cc", default=os.environ.get("HOSTCC", "cc"))
    a = p.parse_args()
    console_test()
    with TemporaryDirectory() as tmp:
        work = Path(tmp)
        original = (a.tree/SRC).read_bytes()
        if sha256(original).hexdigest() != "4967a81000bd651855d866794353eb62ec8b3fd06b30ff20cb1d958d132e95b1":
            raise SystemExit("unexpected 4.4 source")
        source = patch(a.tree,work).read_text()
        setter = "static int msm_dai_q6_set_channel_map("
        if function(source,setter) != function(original.decode(),setter):
            raise SystemExit("changed setter")
        apr = (a.tree/"include/sound/apr_audio-v2.h").read_text(encoding="latin1")
        constants = re.findall(r"^#define\s+(?:SLIMBUS_[0-8]_[RT]X|AFE_PORT_MAX_AUDIO_CHAN_CNT)\s+0x\w+",
                               apr, re.M)
        (work/"setter.inc").write_text("\n".join(constants)+"\n"+function(source,setter)+"\n")
        (work/"check.inc").write_text(function(source,"int pacific_q6_check_map(")+"\n")
        (work/"idle.inc").write_text(function((HERE/"q6map.h").read_text(),
                                              "static bool pacific_idle(")+"\n")
        exe = work/"test"
        subprocess.run([*shlex.split(a.cc), "-O2","-std=c11","-Wall","-Wextra","-Werror",
                        "-I",work,HERE/"test.c","-o",exe], cwd=work, check=True)
        subprocess.run([exe], cwd=work, check=True)


if __name__ == "__main__":
    main()
