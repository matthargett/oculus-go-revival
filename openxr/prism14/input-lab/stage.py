#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""Opt in on a fresh private copy of the Android 14 RAM lab source tree."""
from argparse import ArgumentParser
from pathlib import Path

def stage(fw,launcher):
    path=fw/'framework-loop.c'
    target=fw/'framework-input.h'
    source=path.read_text()
    start='static void run_app_checks(void) {'
    pivot='    check(!chroot(".") && !chdir("/"));'
    if (source.count(start)!=1 or source.count(pivot)!=1 or
        'lab_input_start' in source or target.exists() or target.is_symlink()):
        raise ValueError('Expected a fresh uninstrumented Pacific staging tree')
    source=source.replace(start,'#include "framework-input.h"\n'+start)
    source=source.replace(pivot,pivot+'\n    lab_input_start();')
    header=Path(__file__).with_name('framework-input.h').read_text()
    with target.open('x') as stream:
        stream.write('#define INPUT_LAB_HOME %d\n'%int(launcher))
        stream.write(header)
    path.write_text(source)

if __name__=='__main__':
    ap=ArgumentParser(description=__doc__)
    ap.add_argument('fw',type=Path,help='temporary linux44 source tree')
    ap.add_argument('--launcher',action='store_true',help='one launcher trial instead of two game trials')
    opt=ap.parse_args()
    stage(opt.fw,opt.launcher)
