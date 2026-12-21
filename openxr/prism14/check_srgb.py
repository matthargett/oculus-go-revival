# SPDX-License-Identifier: GPL-3.0-only
"""Verify stock hello_xr GLES SlateGrey in sRGB storage and at presentation."""
import argparse
from pathlib import Path
import re
import struct


def encode(value):
    linear=value/255.
    return round(255*(12.92*linear if linear<=.0031308 else 1.055*linear**(1/2.4)-.055))


def verify(label,rgba):
    expected=tuple(encode(v) for v in (47,79,79))+(255,)
    if len(rgba)!=4 or any(abs(a-b)>2 for a,b in zip(rgba,expected)):
        raise ValueError(f'{label} read {rgba}, expected {expected} within two codes')


def check(log,raw=None):
    if log.count('PacificXR XR_GL_FORMAT requested=0x8c43 storage=0x8c43')!=2:
        raise ValueError('expected two GL_SRGB8_ALPHA8 swapchains')
    if len(re.findall(r'PacificXR XR_GL_WINDOW encoding=0x(?:2601|8c40)\b',log))!=1:
        raise ValueError('unknown output color encoding')
    rows=re.findall(r'PacificXR XR_GL_COLOR eye=(\d) encoding=0x8c40 source=([\d,]+) window=([\d,]+)',log)
    if [r[0] for r in rows]!=['0','1']:
        raise ValueError('missing or duplicate sRGB readback')
    for eye,source,output in rows:
        verify('eye '+eye,tuple(map(int,source.split(','))))
        verify('window '+eye,tuple(map(int,output.split(','))))
    if raw is not None:
        if len(raw)!=16+2560*1440*4 or struct.unpack_from('<3I',raw)!=(2560,1440,1):
            raise ValueError('expected landscape RGBA8 screencap')
        for eye in range(2):
            for x in (320,960):
                offset=16+4*(720*2560+1280*eye+x)
                verify('screencap '+str(eye),tuple(raw[offset:offset+4]))
    return 'PASS sRGB source and window'+(' and screencap' if raw is not None else '')


if __name__=='__main__':
    cli=argparse.ArgumentParser(description=__doc__)
    cli.add_argument('log',type=Path)
    cli.add_argument('capture',type=Path,nargs='?')
    args=cli.parse_args()
    print(check(args.log.read_text(errors='replace'),args.capture.read_bytes() if args.capture else None))
