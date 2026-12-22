#!/usr/bin/env python3
# SPDX-License-Identifier: Apache-2.0
"""Test six-layer cube allocations on one pinned, private RAM guest volume."""
import hashlib
import os
from pathlib import Path
import subprocess
import sys
from tempfile import TemporaryDirectory

PROFILES = {
    '2e922b2417901aafe72b0c89208d1c2c7787cb0508b6e449391c1043b2425d68':
        'a6adac249766d041f06fb036dede5b8da51ed27c3a99af0c10f6fabcd64119e7',
    'fec7838d665cd478aad02fbcd2da2f8232d44e0d522e141a85c4e4f015551a56':
        'eaec520a77c220a7533f37c2b988f57d735d16e0f22c6ea9a7f2b8ad99c7d9df',
    'b30484bd300d1b3080a7da67911c95c6cde04afcee2ad23d8d95e6bd4741d278':
        '082be7339221a6375c8b1d8e343a8d6e852ba13612b93d4752dae0e40667e2a4',
}
MAPPER = 'be716113a1ecf6eeb2bd2c557731be863077e63c5965fc41b2b3a5353d307cad'
HAL = 'vendor/lib64/hw/android.hardware.graphics.mapper@2.0-impl-2.1.so'
# Keep the GPU_MIPMAP_COMPLETE rejection. Allow the GPU_CUBE_MAP bit.
BEFORE = bytes.fromhex('280840f9 1f0567f2 60000054')
AFTER = bytes.fromhex('280840f9 1f0166f2 60000054')


def require(ok, reason):
    if not ok:
        raise ValueError(reason)


def get(path):
    return subprocess.check_output(['unsquashfs', '-cat', str(path), HAL])


def digest(data):
    return hashlib.sha256(data).hexdigest()


def build(src, dst):
    expected = PROFILES.get(digest(src.read_bytes())) if src.is_file() else None
    require(expected, 'wrong input volume')
    require(not dst.exists() and not dst.is_symlink(), 'output must be new')
    old = get(src)
    require(digest(old) == MAPPER, 'wrong mapper')
    require(old[0x3980:0x398c] == BEFORE and old.count(BEFORE) == 1, 'unknown usage check')
    patched = old.replace(BEFORE, AFTER)
    with TemporaryDirectory(dir=dst.parent) as d:
        blob = Path(d) / 'fs'
        result = Path(d) / 'display.sqfs'
        subprocess.run(['unsquashfs', '-processors', '2', '-pf', str(blob), str(src)], check=True)
        data = blob.read_bytes()
        require(data.count(old) == 1, 'ambiguous mapper in volume')
        blob.write_bytes(data.replace(old, patched))
        opts = ('-b 128K -comp gzip -processors 2 -mem 64M -no-duplicates -no-fragments '
                '-no-sparse -Xcompression-level 3 -repro-time 1710659644 -no-progress '
                '-exit-on-error -xattrs -noappend')
        subprocess.run(['mksquashfs', '-', str(result), '-pf', str(blob), *opts.split()], check=True)
        require(get(result) == patched, 'mapper readback mismatch')
        require(digest(result.read_bytes()) == expected, 'unexpected volume digest')
        result.chmod(0o600)
        os.link(result, dst)


if __name__ == '__main__':
    build(*map(Path, sys.argv[1:]))
