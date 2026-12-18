#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""Static host audit for the RAM volume Binder service against the approved framework."""
import hashlib
import json
import os
from pathlib import Path
import re
import subprocess
import sys

manifest=json.loads(Path(sys.argv[1]).read_text())
tool=Path(os.environ['TOOL'])
def readelf(*args):
    return subprocess.check_output([tool/'llvm-readelf',*args], text=True)
def require(ok, issue):
    if not ok:
        raise SystemExit(issue)
for f in ('framework.jar','libbinder_ndk.so'):
    name=('system/framework/' if f.endswith('.jar') else 'system/lib64/')+f
    require(hashlib.sha256(Path(f).read_bytes()).hexdigest()==manifest[name][6],name)
require(subprocess.check_output([sys.executable,'-B','generate.py'])==Path('transactions.h').read_bytes(),
        'stale framework ABI')
exe=Path('ram-vold')
info=readelf('-h',exe)
require('AArch64' in info and 'DYN' in info,'target')
dyn=readelf('-d',exe)
needed=re.findall(r'NEEDED.+?\[(.*?)\]',dyn)
require(needed==['libbinder_ndk.so','liblog.so','libdl.so','libc.so'],'dependency change')
require('RPATH' not in dyn and 'RUNPATH' not in dyn,'runtime search path')
symbols=readelf('--dyn-syms','--wide',exe)
exports=readelf('--dyn-syms','--wide','libbinder_ndk.so')
needed_binder=set(re.findall(r'UND\s+(\w+@LIBBINDER_NDK\w*)',symbols))
offered=set(re.findall(r'\d+\s+(\w+@LIBBINDER_NDK\w*)',exports.replace('@@','@')))
require(needed_binder and needed_binder.issubset(offered),'unresolved Binder ABI '+repr(needed_binder-offered))
other=set(re.findall(r'UND\s+(\w+)@',symbols))
approved=set('lstat statfs memcmp strcmp memcpy memset getuid geteuid getgid getgroups prctl __android_log_print __system_property_get __cxa_atexit __cxa_finalize __libc_init __register_atfork __stack_chk_fail'.split())
extra=other-approved-{s.split('@')[0] for s in needed_binder}
require(not extra,'unreviewed imports '+repr(extra))
print('AArch64, pinned IVold and callback descriptors,',len(needed_binder),'Binder imports, no block or file I/O imports outside stat checks')
