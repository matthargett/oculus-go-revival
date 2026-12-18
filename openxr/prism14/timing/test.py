#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""Exercise both accumulation windows with controlled host clocks."""
import os
from pathlib import Path
import shlex
import subprocess
from tempfile import TemporaryDirectory

here = Path(__file__).resolve().parent
with TemporaryDirectory() as folder:
    work = Path(folder)
    (work / 'android').mkdir()
    (work / 'android/log.h').write_text("""
#define ANDROID_LOG_INFO 4
#define __android_log_print(priority,tag,...) LOG(__VA_ARGS__)
""")
    cc = shlex.split(os.environ.get("CXX", "c++"))
    subprocess.run([*cc, '-std=c++17', '-O2', '-Wall', '-Wextra', '-Werror',
                    '-I', work, here / 'test.cpp', '-o', work / 'test'], check=True)
    subprocess.run([work / 'test'], check=True)
