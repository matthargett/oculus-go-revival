#!/usr/bin/env python3
# SPDX-License-Identifier: BSD-3-Clause
"""Rebase three public Dawn reviews and prepare separate patches for private trees."""
import argparse
import base64
import hashlib
import json
from pathlib import Path
import subprocess
import tempfile
from urllib.request import urlopen

HERE = Path(__file__).resolve().parent
TREES = json.loads((HERE / 'trees.json').read_text())
REVIEWS = {
    347117: ('32db8c1f19ae61b63eb3e8a4f8d778d1d49a1abe',
             'ab64977cfc8cc2226ea5a0f4a450f54a0b100991852d48cdab89890825f740a2'),
    348095: ('5ebe06d4cc5f45126149dfc529a6e2ab607965ac',
             '7fd40ac7f5776d226ead8a3575205fa07a3545909dee44625e951561f7486e29'),
    341276: ('cf68db25303305a612d8e3067d8eca43d0f3390d',
             '84c2f39db3a88fdb8da62060e8a0b6f36ccd3c86d991b7611650092553f7c356'),
}


def digest(data):
    return hashlib.sha256(data).hexdigest()


def reviews(cache):
    for number, (revision, expected) in REVIEWS.items():
        if cache is None:
            url = f'https://dawn-review.googlesource.com/changes/{number}/revisions/{revision}/patch'
            with urlopen(url, timeout=30) as response:
                data = base64.b64decode(response.read())
        else:
            data = (cache / f'{number}.patch').read_bytes()
        if digest(data) != expected:
            raise ValueError(f'unexpected Gerrit review {number} at {revision}')
        yield data


def stage(kind, source, root, changes=()):
    root.mkdir()
    manifest = TREES[kind]
    for name, (old, _) in manifest.items():
        path = source / name
        if old is None:
            if path.exists() or path.is_symlink():
                raise FileExistsError(path)
            continue
        data = path.read_bytes()
        if digest(data) != old:
            raise ValueError(f'unexpected source {path}')
        dest = root / name
        dest.parent.mkdir(parents=True, exist_ok=True)
        dest.write_bytes(data)

    def git(*args, **kw):
        return subprocess.run(['git', *args], cwd=root, capture_output=True, **kw)

    git('init', '-q', check=True)
    git('add', '-f', '.', check=True)
    for data in changes:
        # Gerrit diffs precede this Dawn roll. Only this private scratch tree
        # receives partial applications. Validate every resulting file below.
        res = git('apply', '--reject', '-', input=data)
        rejects = list(root.rglob('*.rej'))
        if res.returncode and not rejects:
            raise ValueError(res.stderr.decode(errors='replace'))
        for reject in rejects:
            reject.unlink()
    name = 'dawn-fixups' if kind == 'dawn' else kind
    git('apply', str(HERE / f'{name}.patch'), check=True)
    actual = {f.relative_to(root).as_posix(): digest(f.read_bytes())
              for f in root.rglob('*') if f.is_file() and '.git' not in f.parts}
    expected = {name: hashes[1] for name, hashes in manifest.items()}
    if actual != expected:
        raise ValueError(f'{kind} rebase mismatch: ' + ', '.join(
            k for k in actual.keys() | expected.keys() if actual.get(k) != expected.get(k)))
    new = [name for name, hashes in manifest.items() if hashes[0] is None]
    if new:
        git('add', '-N', '-f', '--', *new, check=True)
    git('diff', '--check', check=True)
    patch = git('diff', '--no-ext-diff', '--no-color', '--binary', check=True).stdout
    git('apply', '--reverse', '--check', '-', input=patch, check=True)
    print(f'{kind}: {len(manifest)} pinned paths verified')
    return patch


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ('chromium', 'dawn', 'sample', 'out'):
        parser.add_argument('--' + name, type=Path, required=True)
    parser.add_argument('--reviews', type=Path, help='offline directory of decoded NN.patch files')
    parser.add_argument('--check-headers', action='store_true')
    a = parser.parse_args()
    if a.out.exists():
        raise FileExistsError(a.out)
    with tempfile.TemporaryDirectory() as td:
        base = Path(td)
        patches = {k: stage(k, getattr(a, k), base / k,
                            reviews(a.reviews) if k == 'dawn' else ()) for k in TREES}
        if a.check_headers:
            from check_headers import check
            check(base, a.dawn.resolve())
        a.out.mkdir()
        for name, data in patches.items():
            (a.out / f'{name}.patch').write_bytes(data)


if __name__ == '__main__':
    main()
