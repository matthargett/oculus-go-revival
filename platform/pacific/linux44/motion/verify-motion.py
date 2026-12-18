#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""Validate each eye, each transition and a stale-frame control for all three renderers."""
import argparse
import filecmp
from pathlib import Path
import re
import subprocess


def check(helper, ppm, raw, stale=False):
    result=subprocess.run([helper,ppm,raw],capture_output=True,text=True)
    eyes=re.findall(r"^eye=([01]) pixels=1843200 different=(\d+) peak=\d+ mean=[0-9.]+$",
                    result.stdout,re.M)
    if [i for i,_ in eyes] != ["0","1"] or result.returncode != int(stale):
        raise ValueError(f"Unexpected comparison {ppm.name} vs {raw.name}: {result.stderr}")
    if any((int(d)>0)!=stale for _,d in eyes):
        raise ValueError(f"Unexpected eye match {ppm.name} vs {raw.name}")
    print(f"{ppm.stem} vs {raw.stem} differing pixels per eye " +
          " / ".join(d for _,d in eyes) + (" (stale control)" if stale else ""))


def verify(root,log,helper):
    transcript=log.read_text()
    modes=["vulkan","gles","dawn-gles"]
    expected=[f"{m}-{i}" for m in modes for i in range(3)]
    for pattern in (r"^MOTION posted (\S+)\.ppm time=[01]s$",
                    r"^MOTION received (\S+)\.ok wait_ms=[0-9.]+$",
                    r"^PRISM_SF capture=(\S+) rc=0 bytes=14745616$",
                    r"^PRISM_SF acknowledged=(\S+)$"):
        if re.findall(pattern,transcript,re.M)!=expected:
            raise ValueError("Missing, duplicate or unordered frame messages")
    if re.findall(r"^PRISM_SF PASS captured=3 released=(\S+)$",transcript,re.M)!=modes:
        raise ValueError("Incomplete layer lifetime")
    if re.findall(r"^MOTION posted \S+ time=([01])s$",transcript,re.M)!=list("010"*3):
        raise ValueError("Unexpected sample times")
    if transcript.splitlines()[-1]!="finished exit=0 signal=0" or "PACIFIC_RENDER_OK" not in transcript:
        raise ValueError("Renderer did not complete")
    for mode in modes:
        ppm=[root/f"{mode}-{i}.ppm" for i in range(3)]
        raw=[root/f"{mode}-{i}.raw" for i in range(3)]
        for i in range(3):
            check(helper,ppm[i],raw[i])
        for paths in (ppm,raw):
            if not filecmp.cmp(paths[0],paths[2],shallow=False):
                raise ValueError(f"Reset did not reproduce {paths[0].name}")
        check(helper,ppm[1],raw[0],stale=True)
    print("18 full-resolution eye images passed, 33177600 RGB positions compared")


if __name__=="__main__":
    cli=argparse.ArgumentParser(description=__doc__)
    cli.add_argument("capture",type=Path)
    cli.add_argument("log",type=Path)
    cli.add_argument("comparator",type=Path)
    args=cli.parse_args()
    verify(args.capture,args.log,args.comparator.resolve(strict=True))
