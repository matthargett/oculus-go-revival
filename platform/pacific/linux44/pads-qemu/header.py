#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""Writes framework-pad-files.h for init.c with the image builder's own two
functions, so that the pad player passes the checks an image build applies
to it: the pinned digest, a static arm64 program, the names and the text
of the key layouts.

    header.py PADSIM SHA256 OUTPUT-DIRECTORY KERNEL-CONFIG
"""
from pathlib import Path
import sys
from types import SimpleNamespace

sys.path.insert(0, str(Path(__file__).resolve().parent.parent))
import lineage_lab  # noqa: E402

player, digest, include, config = sys.argv[1:]
pads = lineage_lab.pad_sim(SimpleNamespace(pad_sim=Path(player), pad_sim_sha256=digest))
print("header.py:", *lineage_lab.pad_flags(pads, Path(include), set(Path(config).read_text().split())))
