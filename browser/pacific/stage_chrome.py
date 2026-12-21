#!/usr/bin/env python3
# SPDX-License-Identifier: BSD-3-Clause
"""Make a private read-only Pacific lab volume containing stock ChromePublic."""
import argparse
import hashlib
import os
from pathlib import Path
import subprocess
import tempfile

DONOR = '7303bcbfc2a52eb4b1aeec48806233b5190698c481784afa37820318540c3912'
CHROME = '4324252a67fa68f56835e192bdfa9160f73b22d1048241d398411327e2b37f7f'
OUTPUT = 'cb1b1f8848d9293f733e4b35438387bbda21e63b2a3e7d5b46e7ff7fa6aa428b'
SEPARATOR = b'# START OF DATA - DO NOT MODIFY\n#\n'


def require(ok, message):
    if not ok:
        raise ValueError(message)


def digest(source):
    h = hashlib.sha256()
    with source.open('rb') as stream:
        for chunk in iter(lambda: stream.read(1 << 20), b''):
            h.update(chunk)
    return h.hexdigest()


def transfer(src, dst, size):
    while size:
        chunk = src.read(min(1 << 20, size))
        require(chunk, 'truncated payload')
        dst.write(chunk)
        size -= len(chunk)


def insert(src, dst, apk, size):
    # SquashFS pseudo-file records list data offsets in pathname order.
    # Insert a single unprivileged app after CertInstaller. Keep the other
    # owners, SELinux labels, links, modes and file bytes unchanged.
    offset = 0
    cut = None
    base = 'system/app/ChromePublic'
    for line in src:
        if line == b'#\n':
            break
        path, kind, tail = line.decode().rstrip('\n').split(' ', 2)
        require(not path.startswith(base), 'unexpected existing ChromePublic entry')
        if path == 'system/app/CompanionDeviceManager' and kind == 'D':
            require(cut is None, 'duplicate insertion point')
            cut = offset
            label = 'x security.selinux=0tu:object_r:system_file:s0\\000'
            dst.write((f'{base} D 1710659644 755 0 0\n{base} {label}\n'
                       f'{base}/ChromePublic.apk R 1710659644 644 0 0 {size} {cut} 0\n'
                       f'{base}/ChromePublic.apk {label}\n').encode())
        if kind == 'R':
            fields = tail.split()
            require(int(fields[5]) == offset, 'unexpected input offset')
            if cut is not None:
                fields[5] = str(offset + size)
                line = (path + ' R ' + ' '.join(fields) + '\n').encode()
            offset += int(fields[4])
        dst.write(line)
    require(cut is not None and src.read(len(SEPARATOR)) == SEPARATOR, 'bad header')
    dst.write(b'#\n' + SEPARATOR)
    transfer(src, dst, cut)
    transfer(apk, dst, size)
    transfer(src, dst, offset - cut)
    require(not src.read(1) and not apk.read(1), 'trailing data')


def stage(donor, apk, output):
    require(digest(donor) == DONOR, 'expected original services + metadata volume')
    require(digest(apk) == CHROME, 'expected ChromePublic from arm64 revision 1779132')
    require(not output.exists() and not output.is_symlink(), 'choose an unused output')
    with tempfile.TemporaryDirectory(dir=output.parent) as work:
        image = Path(work) / 'framework.sqfs'
        unpack = ['unsquashfs', '-processors', '2', '-pf', '-', donor]
        pack = ['mksquashfs', '-', image, '-pf', '-', '-b', '128K', '-comp', 'gzip',
                '-processors', '4', '-mem', '128M', '-no-duplicates', '-no-fragments',
                '-no-sparse', '-Xcompression-level', '6', '-repro-time', '1710659644',
                '-no-progress', '-exit-on-error', '-xattrs', '-noappend']
        with subprocess.Popen(unpack, stdout=subprocess.PIPE) as source:
            with subprocess.Popen(pack, stdin=subprocess.PIPE) as target:
                with source.stdout, target.stdin, apk.open('rb') as package:
                    insert(source.stdout, target.stdin, package, apk.stat().st_size)
                require(source.wait() == 0 and target.wait() == 0, 'SquashFS failed')
        require(digest(image) == OUTPUT, 'unexpected output, check SquashFS tools and zlib')
        image.chmod(0o600)
        os.link(image, output)


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ('donor', 'apk', 'output'):
        parser.add_argument(name, type=Path)
    args = parser.parse_args()
    stage(args.donor, args.apk, args.output)
    print(OUTPUT, args.output)
