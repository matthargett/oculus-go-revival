#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""Inspect the actual 4.4 AArch64 ASoC machine object's DAI relocations on the host."""
import argparse,struct,sys
from pathlib import Path
p=argparse.ArgumentParser(description=__doc__)
p.add_argument('lab',type=Path)
p.add_argument('out',type=Path)
a=p.parse_args()
sys.path.insert(0,str(a.lab))
from check import tree, require
b=(a.out/'sound/soc/msm/msm8996.o').read_bytes()
require(b[:6]==b'\x7fELF\x02\x01' and b[16:20]==b'\x01\0\xb7\0','wrong object')
off,=struct.unpack_from('<Q',b,40)
step,n,strings=struct.unpack_from('<HHH',b,58)
sh=[struct.unpack_from('<IIQQQQIIQQ',b,off+i*step) for i in range(n)]
def section(idx):
    s=sh[idx]
    return b[s[4]:s[4]+s[5]]
def cstring(data,offset):
    return data[offset:data.index(0,offset)].decode()
names=[cstring(section(strings),s[0]) for s in sh]
sym=names.index('.symtab')
symstr=section(sh[sym][6])
syms=list(struct.iter_unpack('<IBBHQQ',section(sym)))
refs={}
for i,s in enumerate(sh):
    if s[1]!=4 or names[s[7]] not in ('.data','.rodata'): continue
    for addr,info,addend in struct.iter_unpack('<QQq',section(i)):
        if info & 0xffffffff != 257: continue
        _,_,_,idx,val,_=syms[info>>32]
        if idx<len(names) and names[idx].startswith('.rodata.str'):
            refs[s[7],addr]=cstring(section(idx),val+addend)
def links(tag):
    symbol='msm8996_'+tag
    rows=[s for s in syms if cstring(symstr,s[0])==symbol]
    require(len(rows)==1,symbol)
    _,_,_,idx,base,size=rows[0]
    # Pinned 4.4 include/sound/soc.h. The single HDMI entry sets the stride.
    stride,=[s[5] for s in syms if cstring(symstr,s[0])=='msm8996_hdmi_dai_link']
    require(stride==176 and size%stride==0,'new snd_soc_dai_link layout')
    for addr in range(base,base+size,stride):
        yield tuple(refs[idx,addr+field] for field in (0,8,32,40,56,80))
tags=['common_dai_links','tasha_fe_dai_links','tdm_fe_dai_links','common_be_dai_links','tasha_be_dai_links']
rows=[link for t in tags for link in links(t)]
for model in ('1.0','1.1'):
    nodes=tree((a.out/f'arch/arm64/boot/dts/qcom/oculus-pacific-v{model}.dtb').read_bytes())
    card=nodes['/soc/sound-9335']
    require('qcom,tdm-audio-intf' not in card and 'qcom,hdmi-audio-rx' not in card,'unexpected optional links')
    platforms=set(card['asoc-platform-names'].decode().split('\0'))
    mi2s={int.from_bytes(n['qcom,msm-dai-q6-mi2s-dev-id'],'big') for n in nodes.values()
          if n.get('compatible')==b'qcom,msm-dai-q6-mi2s\0' and n.get('status')!=b'disabled\0'}
    print('v'+model,len(rows),'compiled links; missing required platform names',sorted({r[5] for r in rows}-platforms))
    print('MI2S enabled IDs',sorted(mi2s))
    for name,stream,cpu,codec,dai,platform in rows:
        if cpu in ('MultiMedia1','MultiMedia5','msm-dai-q6-dev.16396') or cpu.startswith('msm-dai-q6-mi2s'):
            flags=[]
            if cpu.startswith('msm-dai-q6-mi2s.') and int(cpu.rsplit('.',1)[1]) not in mi2s: flags.append('MI2S_ID_ABSENT')
            if 'tfa98' in codec and not any(b'tfa98' in n.get('compatible',b'') for n in nodes.values()): flags.append('TFA_ABSENT')
            print(stream,cpu,codec,dai,platform,*flags)
