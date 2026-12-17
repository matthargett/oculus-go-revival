"""Download pinned, digest-checked inputs into the build directory only."""
import hashlib
from pathlib import Path, PurePosixPath
import shutil
import sys
import tarfile
import urllib.request

DAWN = '8160642ae8abc4f428f909e7d8aecfda7bd05dcb'
BASE = 'https://github.com/google/dawn/releases/download/v20261215.210404/'
CTS = '4bb3570b7ec5a0b76926627fd6ac1a07c437b718'


def fetch(name, url, digest):
    path = Path(name)
    if not path.is_file():
        print('Fetching', url, flush=True)
        with urllib.request.urlopen(url, timeout=180) as source, path.open('wb') as target:
            shutil.copyfileobj(source, target)
    if hashlib.sha256(path.read_bytes()).hexdigest() != digest:
        raise ValueError(f'Unexpected SHA-256 for {name}, remove this file before retrying')
    return path


def unpack(archive, folder, prefix=''):
    with tarfile.open(archive) as tar:
        for entry in tar:
            if not entry.isfile():
                continue
            subpath = PurePosixPath(*PurePosixPath(entry.name).parts[1:])
            if subpath.is_absolute() or '..' in subpath.parts:
                raise ValueError(entry.name)
            if not str(subpath).startswith(prefix):
                continue
            path = Path(folder) / subpath
            path.parent.mkdir(exist_ok=True, parents=True)
            with tar.extractfile(entry) as src, path.open('wb') as dst:
                shutil.copyfileobj(src, dst)


unpack(fetch('dawn.tar.gz', BASE + f'dawn-android-{DAWN}.tar.gz',
             '8de1b0907ea40c49656a8aadc0cce357dc33678f21f887ebfcf163b6cd9d3f04'),
       '.', 'arm64-v8a/libwebgpu_dawn.a')
unpack(fetch('headers.tar.gz', BASE + f'dawn-headers-{DAWN}.tar.gz',
             'f8044f2107ee9398d01daa11f7a36a3c59569181f3392d7d35d72668232874bb'),
       'dawn-headers', 'include/')
fetch('dawn-license.txt', f'https://raw.githubusercontent.com/google/dawn/{DAWN}/LICENSE',
      '1c43dfd13b306e5bac47839ea90cd1882249a75c92963ade400d4c1165e42228')
if 'checks' in sys.argv:
    unpack(fetch('quickjs.tar.xz', 'https://bellard.org/quickjs/quickjs-2025-09-13-2.tar.xz',
                 '996c6b5018fc955ad4d06426d0e9cb713685a00c825aa5c0418bd53f7df8b0b4'),
           'quickjs')
    unpack(fetch('cts.tar.gz', f'https://codeload.github.com/gpuweb/cts/tar.gz/{CTS}',
                 'e4c3e42d2a3184674a27171e4f772fdff50a16ef341895348f6ccc7993a0bac9'),
           'webgpu')
