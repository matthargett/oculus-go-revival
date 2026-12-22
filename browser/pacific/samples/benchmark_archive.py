#!/usr/bin/env python3
# SPDX-License-Identifier: BSD-3-Clause
"""Make a byte-pinned subset for the input benchmark in the RAM guest."""
import argparse
from hashlib import sha256
from pathlib import Path
import tempfile
from zipfile import ZipFile, ZipInfo

ROOT = 'webxr-samples-6d548461574f733e2d0578deb32b6f0387735dab/'
SOURCE = 'c615cc92b333e7e9c6411c99d1a25ec8395b872723ddeb8b06a5a169658a3429'
OUTPUT = 'd9da6aac945e7a9a88e029421c4f5a77dc0b5a7f8f17ba0312b5de72f00a5a53'


def select(name):
    if not name.startswith(ROOT) or name.endswith('/'):
        return False
    path = name[len(ROOT):]
    return not path.startswith('media/') or path.startswith('media/gltf/cube-room/')


def subset(source, dest):
    if source.resolve() == dest.resolve():
        raise ValueError('use a separate output path')
    with source.open('rb') as f:
        h = sha256()
        for chunk in iter(lambda: f.read(1024 * 1024), b''):
            h.update(chunk)
        if h.hexdigest() != SOURCE:
            raise ValueError('unexpected sample archive')
        with ZipFile(f) as z, tempfile.TemporaryDirectory(dir=dest.parent) as tmp:
            archive = Path(tmp) / 'benchmark.zip'
            with ZipFile(archive, 'w') as out:
                for name in sorted(filter(select, z.namelist())):
                    entry = ZipInfo(name)
                    entry.create_system = 3
                    entry.external_attr = 0o100644 << 16
                    out.writestr(entry, z.read(name))
            digest = sha256(archive.read_bytes()).hexdigest()
            if digest != OUTPUT:
                raise ValueError('unexpected output ' + digest)
            with dest.open('xb') as sink:
                sink.write(archive.read_bytes())


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('source', type=Path)
    parser.add_argument('dest', type=Path)
    args = parser.parse_args()
    subset(args.source, args.dest)
