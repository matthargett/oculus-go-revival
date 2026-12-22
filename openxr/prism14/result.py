#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""Check a single app's private guest log, scoped from launch until stop."""
from pathlib import Path
import argparse
import re

def result(log, backend):
    # A single Vulkan session may be native or Dawn. Verify package identity too.
    api = 'GLES' if backend in ('gles','dawn') else 'Vulkan'
    activity = 'org.gorevival.xr14.' + backend
    if not re.search(r'ActivityManager Start proc [0-9]+:' + re.escape(activity) + r'/', log):
        raise ValueError('no managed application process start for ' + activity)
    if len(re.findall(r'ActivityManager Start proc [0-9]+:org\.gorevival\.xr14\.', log)) != 1:
        raise ValueError('expected one Prism process, isolate the log to this run')
    frame = re.search(r'XR_RGB ' + api + r' PASS window=(1440x2560|2560x1440) eyes=1280x1440x2 '
                      r'released=([0-9a-f]{8})/([0-9a-f]{8}) presentedBuffer=([0-9a-f]{8})/([0-9a-f]{8}) '
                      r'mismatch=0/0 total=3686400\b', log)
    if not frame:
        raise ValueError('missing full projection comparison')
    window, l, r, left, right = frame.groups()
    if (l, r) != (left, right) or left == right:
        raise ValueError('invalid stereo hashes')
    post = log[frame.end():]
    if not re.search(r'SF post ' + api + r' frame=1\b', post):
        raise ValueError('no successful first window post')
    frames = [int(n) for n in re.findall(r'SF post ' + api + r' frame=([0-9]+)\b',post)]
    if max(frames) < 4:
        raise ValueError('no sustained window activity')
    if re.search(r'XR_RGB (?:GLES|Vulkan) FAIL|Fatal signal|FATAL EXCEPTION|JNI FatalError',log):
        raise ValueError('failure during activity')
    return dict(client=backend,window=window,eyes='1280x1440x2',left=l,right=r,lastPost=max(frames))

if __name__ == '__main__':
    p=argparse.ArgumentParser(description=__doc__)
    p.add_argument('client',choices=('gles','vulkan','dawn'))
    p.add_argument('log',type=Path)
    a=p.parse_args()
    print(result(a.log.read_text(errors='replace'),a.client))
