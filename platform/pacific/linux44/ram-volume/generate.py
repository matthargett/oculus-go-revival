#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""Extract Android's private IVold transaction IDs from the pinned framework."""
import hashlib
import os
from pathlib import Path
import re
import subprocess
from tempfile import TemporaryDirectory
import zipfile

source=Path("framework.jar")
if hashlib.sha256(source.read_bytes()).hexdigest() != "580e70fea0a8c46ded0ce3f522645deab2bc7bec47f1e12a14cb9d36015ce873":
    raise SystemExit("framework.jar differs from the Android 14 lab")
with TemporaryDirectory() as d, zipfile.ZipFile(source) as z:
    dex=Path(d)/"classes3.dex"
    dex.write_bytes(z.read("classes3.dex"))
    data=subprocess.check_output(["dexdump", dex],env=dict(os.environ,LC_ALL="C")).decode(errors="replace")
def dump(name):
    return data.split("Class descriptor  : 'Landroid/os/"+name+";'", 1)[1].split("Class descriptor",1)[0]
def fields(name):
    methods=dict(re.findall(r"name\s+: '(\w+)'\n\s+type\s+: '(\(.*?)'", dump(name)))
    ids=re.findall(r"name\s+: 'TRANSACTION_(\w+)'\n[^#]*?value\s+: (\d+)", dump(name+"$Stub"))
    return [(int(code), key, methods[key]) for key,code in ids]
ivold=sorted(fields("IVold"))
assert [v[0] for v in ivold] == list(range(1,77))
assert (2,"onFinished","(ILandroid/os/PersistableBundle;)V") in fields("IVoldTaskListener")
print("// SPDX-License-Identifier: GPL-2.0-only")
print("// Generated from the pinned LineageOS 21 framework.jar by generate.py")
print("enum {")
for code,key,signature in ivold:
    print(f"    V_{key} = {code}, // {signature}")
print("    Task_onFinished = 2,\n};")
