#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""Independently decode the checked-in fixtures without a Go or vendor files."""
from pathlib import Path
import re
import struct
import subprocess
import sys

ffmpeg = sys.argv[1] if len(sys.argv) > 1 else "ffmpeg"
header = Path(__file__).with_name("venus-fixtures.h").read_text()
seen = set()
for fmt in ("h264", "hevc", "vp9"):
    if fmt=="vp9":
        header = Path(__file__).with_name("venus-vp9.h").read_text()
    body = re.search(rf"vf_{fmt}\[\] = {{([^}}]+)}}", header).group(1)
    stream = bytes(int(x, 16) for x in re.findall(r"0x([0-9a-f]{2})", body))
    want = int(re.search(rf"VF_{fmt.upper()}_HASH UINT64_C\((0x[0-9a-f]+)\)", header).group(1), 16)
    demuxer, packet = fmt, stream
    if fmt=="vp9":
        # Profile 0 key frame and VP9 sync code. Only FFmpeg gets an IVF header.
        assert stream[:4] == bytes.fromhex("82498342")
        demuxer = "ivf"
        packet = struct.pack("<4sHH4sHHIIIIIQ",b"DKIF",0,32,b"VP90",1920,1080,
                             30,1,1,0,len(stream),0) + stream
    result = subprocess.run([ffmpeg, "-nostdin", "-loglevel", "error", "-xerror",
                             "-f", demuxer, "-i", "-", "-pix_fmt", "nv12", "-f", "rawvideo", "-"],
                            input=packet, stdout=subprocess.PIPE, check=True)
    frame = result.stdout
    assert len(frame) == 1920*1080*3//2
    # Sample each quadrant, requiring expected limited range Y and interleaved UV.
    for i, yuv in enumerate(((81,90,240),(145,54,34),(41,240,110),(210,16,146))):
        x, y = (i%2)*960+480, (i//2)*540+270
        uv = 1920*1080 + (y//2)*1920 + x
        values = (frame[y*1920+x], frame[uv], frame[uv+1])
        if fmt=="vp9":
            target = ((41,240,110),(210,16,146),(81,90,240),(145,54,34))[i]
        else:
            target = yuv if fmt == "hevc" else tuple(255-n for n in yuv)
        assert all(abs(a-b) <= 2 for a, b in zip(values, target)), (fmt, i, values, target)
    h = 0xcbf29ce484222325
    for value in frame:
        h = ((h ^ value) * 0x100000001b3) % (1 << 64)
    assert h == want and h not in seen
    seen.add(h)
    print(f"{fmt} input={len(stream)} visible={len(frame)} fnv64={h:016x}")
