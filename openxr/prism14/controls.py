#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""Negative controls for verify_series. Supply a previously passing series."""
from pathlib import Path
import subprocess
import sys
from tempfile import TemporaryDirectory


def main(tool, paths):
    def check(case, files, reason):
        p = subprocess.run([tool, *files], capture_output=True, text=True)
        if p.returncode != int(bool(reason)) or p.stderr.strip() not in reason.split('|'):
            raise ValueError(f'{case} unexpected {p.returncode=} {p.stderr=} {p.stdout=}')
        print(f'{case} {"rejected" if reason else "passed"} {p.stderr.strip()}')

    check('original', paths, '')
    check('stale stock', [paths[0], paths[0], *paths[2:]], 'stale eye')
    check('stale trial', [*paths[:4], paths[3], paths[5]], 'stale eye')
    with TemporaryDirectory(dir='.') as tmp:
        bad = Path(tmp) / 'control'
        png = bytearray(paths[0].read_bytes())
        png[-1] ^= 1
        bad.write_bytes(png)
        check('PNG CRC', [bad, *paths[1:]], 'bad PNG CRC')
        raw = paths[3].read_bytes()
        bad.write_bytes(raw[:-4])
        check('short trial', [*paths[:3], bad, *paths[4:]], 'bad Android 14 raw length')
        bad.write_bytes(bytes(16)+raw[16:])
        check('trial header', [*paths[:3], bad, *paths[4:]],
              'expected Android 14 little-endian RGBA/RGBX raw')
        # A direct copy of each *already warped* eye has different geometry
        # from the other eye. Also test swaps/duplicates in rectified space
        # in verify_series itself.
        if raw[:8] != b'\x00\x0a\x00\x00\xa0\x05\x00\x00':
            raise ValueError('negative control expects landscape 2560x1440')
        next_raw = paths[4].read_bytes()
        for case in ['swap', 'duplicate', 'blank', 'single stale', 'trim']:
            buf = bytearray(raw)
            for y in range(1440):
                i = 16+y*10240
                left, right = raw[i:i+5120], raw[i+5120:i+10240]
                if case == 'swap':
                    buf[i:i+10240] = right + left
                elif case == 'duplicate':
                    buf[i+5120:i+10240] = left
                elif case == 'blank':
                    buf[i:i+5120] = bytes(5120)
                elif case == 'single stale':
                    buf[i+5120:i+10240] = next_raw[i+5120:i+10240]
                elif case == 'trim' and y < 300:
                    buf[i:i+10240] = bytes(10240)
            bad.write_bytes(buf)
            reason = 'ambiguous or reversed stereo'
            if case == 'duplicate':
                reason = 'duplicated eye'
            elif case == 'single stale':
                reason = 'stale eye|ambiguous or reversed stereo'
            elif case == 'swap':
                reason = 'green coverage mismatch|ambiguous or reversed stereo'
            elif case == 'trim':
                reason = 'green coverage mismatch'
            check(case, [*paths[:3], bad, *paths[4:]], reason)


if __name__ == '__main__':
    if len(sys.argv) != 8:
        sys.exit('Usage: controls.py ./verify_series stock{1,2,3}.png trial{1,2,3}.raw')
    main(sys.argv[1], list(map(Path,sys.argv[2:])))
