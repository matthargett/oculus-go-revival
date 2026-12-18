#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""Stage a private ART interpreter from a matching verified Lineage 21 image."""
import argparse
import io
import os
from pathlib import Path
import re
import stat
import subprocess
import zipfile
from dissect.extfs import ExtFS

cli = argparse.ArgumentParser(description=__doc__)
cli.add_argument('image', type=Path, help='raw ext4 system.img')
cli.add_argument('output', type=Path, help='new local directory')
cli.add_argument('--readelf', default='llvm-readelf')
args = cli.parse_args()
os.umask(0o077)
root = args.output
root.mkdir()
fs = ExtFS(args.image.open('rb'))
def regular(node, limit=96 << 20):
    if node.filetype != stat.S_IFREG or not 0 < node.size <= limit:
        raise ValueError("expected bounded regular file")
    data = node.open().read()
    if len(data) != node.size:
        raise ValueError("short read")
    return data

def apex(name):
    data = regular(fs.get('/system/apex/com.android.' + name + '.apex'))
    with zipfile.ZipFile(io.BytesIO(data)) as z:
        if z.getinfo('apex_payload.img').file_size > 96 << 20:
            raise ValueError("oversized APEX")
        return ExtFS(io.BytesIO(z.read('apex_payload.img')))

packages = {k:apex(k) for k in ('art','i18n','tzdata','conscrypt','runtime','os.statsd')}
def save(name, data, mode=0o444):
    if not re.fullmatch(r'[a-zA-Z0-9_+./-]+',name) or '..' in name or name.startswith('/'):
        raise ValueError(name)
    path = root / name
    path.parent.mkdir(parents=True,exist_ok=True)
    with path.open('xb') as f:
        f.write(data)
    path.chmod(mode)

def needed(data):
    if data[:6] != b'\x7fELF\x02\x01' or data[18:20] != b'\xb7\0':
        raise ValueError("expected ARM64 ELF")
    out=subprocess.check_output([args.readelf,'-d','-'],input=data).decode()
    return re.findall(r'NEEDED.*?\[(.*?)\]',out)

def library(name):
    if not re.fullmatch(r'[A-Za-z0-9_+.-]+\.so',name):
        raise ValueError(name)
    for key in ('art','i18n','os.statsd','conscrypt','runtime'):
        d=packages[key].get('/lib64').listdir()
        if name in d and d[name].filetype == stat.S_IFREG:
            return regular(d[name])
    if name=='libdl_android.so':
        return regular(packages['runtime'].get('/lib64/bionic/'+name))
    return regular(fs.get('/system/lib64/'+name))

launcher=regular(packages['art'].get('/bin/dalvikvm64'))
save('bin/dalvikvm64',launcher,0o555)
pending=needed(launcher)+['libart.so','libart-compiler.so','libartpalette-system.so','libopenjdkjvm.so',
    'libjavacore.so','libopenjdk.so','libicu_jni.so','libandroidio.so','libjavacrypto.so']
# The running recovery's linker provides its own matching bionic.
seen={'libc.so','libm.so','libdl.so','ld-android.so'}
while pending:
    name=pending.pop(0)
    if name in seen:
        continue
    data=library(name)
    save('lib64/'+name,data)
    seen.add(name)
    pending.extend(needed(data))

jars=['art/core-oj','art/core-libart','art/okhttp','art/bouncycastle',
      'art/apache-xml','i18n/core-icu4j','conscrypt/conscrypt']
for entry in jars:
    key,stem=entry.split('/')
    path='javalib/'+stem+'.jar'
    data=regular(packages[key].get('/'+path))
    with zipfile.ZipFile(io.BytesIO(data)) as z:
        z.getinfo('classes.dex')
    save(path,data)
for key, path in [('i18n','etc/icu/icudt72l.dat'),('tzdata','etc/icu/icu_tzdata.dat'),
                  ('tzdata','etc/tz/tzdata'),('tzdata','etc/tz/tz_version')]:
    save(path,regular(packages[key].get('/'+path)))
public=regular(fs.get('/system/etc/public.libraries.txt')).decode().splitlines()
save('etc/public.libraries.txt',(''.join(s+'\n' for s in public if s.split() and s.split()[0] in seen)).encode())
save('boot.list',(' '.join(s.split('/')[1] for s in jars)+'\n').encode())
save('run',Path(__file__).with_name('run-art.sh').read_bytes(),0o555)
print(f'{len(seen)-4} ARM64 libraries, {len(jars)} boot JARs, {sum(p.stat().st_size for p in root.rglob("*") if p.is_file())} bytes')
