#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""Verify the private diagnostic, including exact isolation and the 8 vendor blobs."""
import argparse, gzip, hashlib, stat, struct, sys, zlib
from pathlib import Path
p=argparse.ArgumentParser(description=__doc__)
for k in ('lab','out','query','img'):
    p.add_argument(k,type=Path)
a=p.parse_args()
sys.path.insert(0,str(a.lab))
from probe import ISOLATE, PAGE, isolated, package, tree, require
from adsp_lab import MANIFEST
from lab import Lab
from types import SimpleNamespace
d=a.img.read_bytes()
h=struct.unpack_from('<8s10I',d)
k,r=h[1],h[3]
off=PAGE+((k+PAGE-1)//PAGE)*PAGE
kernel=d[PAGE:PAGE+k]
ram=d[off:off+r]
require(d==package(kernel,ram,h[10]),'unexpected Android v0 geometry, cmdline, hash or padding')
zipper=zlib.decompressobj(31);raw=zipper.decompress(kernel,128<<20)
require(zipper.eof and raw==(a.query/'arch/arm64/boot/Image').read_bytes(),'wrong kernel')
require(b'pacific_avcs_state\0' in raw and b'Linux version 4.4.302-pacific' in raw,'missing test')
tail=zipper.unused_data
for i in range(2):
    n=struct.unpack_from('>I',tail,4)[0];dt=tail[:n];tail=tail[n:]
    base=(a.out/f'arch/arm64/boot/dts/qcom/oculus-pacific-v1.{i}.dtb').read_bytes()
    flags=SimpleNamespace(adsp=True,kgsl=False,venus=False,imu=False)
    require(dt==isolated(base,a.out/'scripts/dtc/dtc',False,Lab(flags)),'unexpected device tree change')
    nodes=tree(dt)
    active={p for p,node in nodes.items() if ISOLATE.intersection(node.get('compatible',b'').decode().split('\0'))
            and node.get('status',b'ok\0') in (b'ok\0',b'okay\0')}
    require(active=={'/soc/qcom,lpass@9300000'},'unexpected live peripherals')
    require(nodes['/soc/sound-9335']['status']==b'disabled\0','card not disabled')
    require(nodes['/']['model'] in (b'Oculus Pacific CNC\0',b'Oculus Pacific EVT\0'),'board ID')
    print('v1.%d only LPASS retained among isolated nodes, sound card disabled'%i)
require(not tail,'unexpected DTB tail')
cpio=gzip.decompress(ram)
require(len(cpio)<12<<20,'oversize ramdisk')
i=0; files={}
while i<len(cpio):
    require(cpio[i:i+6]==b'070701','newc header')
    nums=[int(cpio[i+6+j*8:i+14+j*8],16) for j in range(13)]
    i+=110
    name=cpio[i:i+nums[11]-1].decode()
    i=(i+nums[11]+3)&~3
    if name=='TRAILER!!!':break
    require(name not in files and not stat.S_ISBLK(nums[1]),'duplicate or block device')
    files[name]=cpio[i:i+nums[6]]
    i=(i+nums[6]+3)&~3
require(name=='TRAILER!!!' and not any(cpio[i:]),'unexpected trailing data')
allow=set('sys proc dev dev/console dev/kmsg dev/null dev/urandom dev/fb0 init lab lib lib/firmware'.split())
allow.update('lib/firmware/'+k for k in MANIFEST)
require(set(files)==allow,'unexpected cpio contents')
for key,(size,sha) in MANIFEST.items():
    data=files['lib/firmware/'+key]
    require(len(data)==size and hashlib.sha256(data).hexdigest()==sha,key)
require(b'/sys/kernel/pacific_avcs_state' in files['lab'],'missing worker')
for key in ('init','lab'):
    block=files[key]
    require(block[:6]==b'\x7fELF\x02\x01' and block[16:20]==b'\x02\x00\xb7\x00',key)
    step,n=struct.unpack_from('<HH',block,54)
    for j in range(n):
        kind=struct.unpack_from('<I',block,struct.unpack_from('<Q',block,32)[0]+j*step)[0]
        require(kind not in (2,3),'not static')
print('Verified static ARM64 init and lab, no block devices, approved Go firmware only')
print('SHA-256',hashlib.sha256(d).hexdigest(),'bytes',len(d))
