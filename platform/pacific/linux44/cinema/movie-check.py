#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""Match a guarded screencap of direct SBS playback to the original HEVC frames."""
from pathlib import Path
import subprocess, sys, os, struct, argparse
ff=os.environ.get('FFMPEG','ffmpeg')
def ffmpeg(args, data=None):
    return subprocess.run([ff,'-nostdin','-loglevel','error']+args,input=data,
        stdout=subprocess.PIPE,check=True).stdout
# 1/4 of original per axis, including the black padding.
W,H=192,54
N=W*H
def references(movie):
    data=ffmpeg(['-i',str(movie),'-an','-vf','scale=192:54:flags=area','-pix_fmt','gray','-f','rawvideo','-'])
    if len(data)!=180*N: raise ValueError('unexpected reference duration')
    return [data[i:i+N] for i in range(0,len(data),N)]
def eyes(im):
    return tuple(b''.join(im[i:i+W//2] for i in range(start,len(im),W))
                 for start in (0,W//2))
def mae(a,b):
    if len(a)!=len(b) or not a: raise ValueError('invalid sample sizes')
    return sum(abs(x-y) for x,y in zip(a,b))/len(a)
def compare(refs,shot):
    w,h,fmt,_=struct.unpack_from('<4I',shot)
    if (w,h) not in [(1440,2560),(2560,1440)] or fmt not in (1,2) or len(shot)!=16+w*h*4:
        raise ValueError('expected full display RGBA/RGBX with 16-byte header')
    filters=('transpose=cclock,' if h>w else '')+'crop=2560:720:0:360,scale=192:54:flags=area'
    gray=ffmpeg(['-f','rawvideo','-pix_fmt','rgba','-s',f'{w}x{h}','-i','pipe:0',
        '-vf',filters,'-pix_fmt','gray','-f','rawvideo','-'],shot[16:])
    score,n=min((mae(ref,gray),i) for i,ref in enumerate(refs))
    l,r=eyes(gray)
    a,b=eyes(refs[n])
    own=mae(l,a),mae(r,b)
    cross=mae(l,b),mae(r,a)
    print(f'frame={n} mean_gray_error={score:.3f} left={own[0]:.3f} right={own[1]:.3f} swapped={cross[0]:.3f}/{cross[1]:.3f} delta={mae(l,r):.3f}')
    if max(own)>7 or min(x-y for x,y in zip(cross,own))<0.4 or mae(l,r)<1:
        raise ValueError('weak source match, duplicated eyes or wrong order')
    return n

def controls(movie,refs):
    raw=ffmpeg(['-i',str(movie),'-an','-vf','select=eq(n\\,80),scale=2560:720,pad=2560:1440:0:360','-frames:v','1','-pix_fmt','rgba','-f','rawvideo','-'])
    header=struct.pack('<4I',2560,1440,1,1)
    if compare(refs,header+raw)!=80: raise ValueError('wrong positive frame')
    p=1280*4
    for indexes in [(0,0),(1,1),(1,0)]:
        bad=b''.join(raw[j+k*p:j+(k+1)*p] for j in range(0,len(raw),2*p) for k in indexes)
        try: compare(refs,header+bad)
        except ValueError: continue
        raise ValueError('negative control accepted')
    print('PASS reference frame, both duplicated-eye cases and swapped control')
if __name__=='__main__':
    p=argparse.ArgumentParser(description=__doc__)
    p.add_argument('movie',type=Path)
    p.add_argument('raw',type=Path,nargs='?')
    a=p.parse_args()
    refs=references(a.movie)
    if a.raw: compare(refs,a.raw.read_bytes())
    else: controls(a.movie,refs)
