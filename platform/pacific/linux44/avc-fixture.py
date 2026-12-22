#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""Prepare a private first AVC access unit and software-decoded NV12 reference."""
import argparse
import hashlib
import re
from pathlib import Path
import struct
import subprocess

SIZES = {(640,640), (1920,1080), (1920,2160), (3840,1920), (3840,2160), (4300,4300)}


def make(ffmpeg, path, dest):
    def run(args, stdin=None):
        return subprocess.run([ffmpeg,"-nostdin","-v","error","-threads","3",*args],
                              input=stdin, stdout=subprocess.PIPE, check=True).stdout
    frame = run(["-i",str(path),"-map","0:v:0","-frames:v","1","-c:v","copy",
                 "-bsf:v","h264_mp4toannexb","-f","h264","-"])
    types = {nal[0]&31 for nal in re.split(rb"\x00\x00\x00?\x01",frame) if nal}
    if not (0<len(frame)<=4*1024**2 and {5,7,8}<=types):
        raise ValueError("Expected one bounded IDR and its AVC SPS/PPS")
    y4m = run(["-xerror","-f","h264","-i","-","-frames:v","1","-pix_fmt","yuv420p",
               "-f","yuv4mpegpipe","-"],frame)
    header, frame_header, planes = y4m.split(b"\n",2)
    values={key[:1]:key[1:] for key in header.split()[1:]}
    width,height=int(values[b"W"]),int(values[b"H"])
    y=width*height
    if ((width,height) not in SIZES or not frame_header.startswith(b"FRAME") or
            not values[b"C"].startswith(b"420") or len(planes)!=y*3//2):
        raise ValueError("Unexpected frame dimensions or chroma layout")
    pixels=bytearray(planes)
    pixels[y::2]=planes[y:y+y//4]
    pixels[y+1::2]=planes[y+y//4:]
    checksum=14695981039346656037
    for b in pixels:
        checksum=(checksum^b)*1099511628211 & ((1<<64)-1)
    print(path.name,width,height,"bytes",len(frame),"sha256",hashlib.sha256(frame).hexdigest(),
          "nv12",f"{checksum:016x}","Y range", min(pixels[:width*height]),max(pixels[:width*height]))
    with dest.open("xb") as out:
        out.write(struct.pack("<4sIIIQ",b"AVC1",width,height,len(frame),checksum))
        out.write(frame)


if __name__ == "__main__":
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument("input",type=Path)
    parser.add_argument("output",type=Path)
    parser.add_argument("--ffmpeg",default="ffmpeg")
    args=parser.parse_args()
    make(args.ffmpeg,args.input,args.output)
