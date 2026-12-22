#!/usr/bin/env python3
# SPDX-License-Identifier: Apache-2.0
"""Reassemble one graphics capability report from the app's tagged log records."""
import argparse
import base64
import json
from pathlib import Path
import re
import zlib


NAMES = ('vulkan', 'egl', 'front')
MARKER = re.compile(r'(?:^|\s)GoCapabilities\s*:?\s+(CAP(?:BEGIN|DONE|DATA)\b.*)')


def unique(items):
    out = {}
    for key, value in items:
        if key in out:
            raise ValueError('repeated JSON key')
        out[key] = value
    return out


def extract(lines):
    report = {}
    chunks = []
    count = 0
    begun = done = False
    for raw in lines:
        m = MARKER.search(raw.rstrip())
        if not m:
            continue
        fields = m[1].split()
        if fields == ['CAPBEGIN', '1'] and not begun:
            begun = True
            continue
        if not begun or done:
            raise ValueError('expected one complete launch')
        if fields == ['CAPDONE', '1'] and len(report) == len(NAMES):
            done = True
            continue
        if len(fields) != 5 or fields[0] != 'CAPDATA':
            raise ValueError('unexpected or incomplete graphics probe')
        stage, index, size = map(int, fields[1:4])
        if stage != len(report) or stage >= len(NAMES) or index != len(chunks):
            raise ValueError('missing, reordered or repeated chunk')
        if not 1 <= size <= 512 or (count and count != size) or len(fields[4]) > 1800:
            raise ValueError('invalid chunk sizes')
        count = size
        chunks.append(fields[4])
        if len(chunks) != count:
            continue
        payload = base64.b64decode(''.join(chunks), validate=True)
        stream = zlib.decompressobj(31)
        data = stream.decompress(payload, 2 * 1024 * 1024)
        if not stream.eof or stream.unused_data:
            raise ValueError('invalid or oversized gzip stream')
        value = json.loads(data.decode('ascii'), object_pairs_hook=unique)
        if not isinstance(value, dict) or type(value.get('hasWindow')) is not bool:
            raise ValueError('missing window status')
        report[NAMES[stage]] = value
        chunks = []
        count = 0
    if not done:
        raise ValueError('graphics probe did not complete')
    for lib in ('egl', 'gles'):
        obj = report['egl'] if lib == 'egl' else report['egl'].get('gles', {})
        if isinstance(obj.get('extensions'), str):
            obj['extensions'] = sorted(obj['extensions'].split())
    return {'schema': 1, **report}


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('log', type=Path)
    args = parser.parse_args()
    with args.log.open(errors='replace') as inp:
        print(json.dumps(extract(inp), indent=2, sort_keys=True, allow_nan=False))


if __name__ == '__main__':
    main()
