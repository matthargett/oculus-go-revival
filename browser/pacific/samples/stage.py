#!/usr/bin/env python3
# SPDX-License-Identifier: BSD-3-Clause
"""Download exact private lab inputs or verify an already-staged copy."""
import argparse
import hashlib
from pathlib import Path
import re
import subprocess
import tempfile
from urllib.parse import urlsplit

HERE = Path(__file__).resolve().parent
HOSTS = {"cdn.jsdelivr.net", "immersive-web.github.io", "codeload.github.com",
         "oculus-mp4.s3.amazonaws.com"}


def inputs():
    seen = set()
    for line in (HERE / "sources.lock").read_text().splitlines():
        digest, name, url = line.split()
        source = urlsplit(url)
        if (not re.fullmatch(r"[0-9a-f]{64}", digest)
                or name in seen or ".." in name or "//" in name
                or not re.fullmatch(r"deps/[a-zA-Z0-9_./-]+|samples\.zip|everest\.mp4", name)
                or source.scheme != "https" or source.netloc not in HOSTS):
            raise ValueError("Invalid or duplicate pin for " + name)
        seen.add(name)
        yield digest, name, url


def sha256(path):
    digest = hashlib.sha256()
    with path.open("rb") as stream:
        for chunk in iter(lambda: stream.read(1024 * 1024), b""):
            digest.update(chunk)
    return digest.hexdigest()


def stage(digest, path, url, verify):
    if not path.exists() and not verify:
        path.parent.mkdir(parents=True, exist_ok=True)
        with tempfile.TemporaryDirectory(dir=path.parent) as scratch:
            downloaded = Path(scratch) / "download"
            subprocess.run(["curl", "-q", "--proto", "=https", "--proto-redir", "=https",
                            "--max-time", "240", "--retry", "2", "-fsSL", url,
                            "--output", str(downloaded)], check=True)
            if sha256(downloaded) != digest:
                raise ValueError(f"Source drift for {path.name}. Review the upstream change.")
            downloaded.rename(path)
    if not path.is_file() or sha256(path) != digest:
        raise ValueError(f"Missing or mismatched file {path}")


def main():
    cli = argparse.ArgumentParser(description=__doc__)
    cli.add_argument("--everest", action="store_true", help="Also stage the 38 MB default external clip")
    cli.add_argument("--verify", action="store_true", help="No network access")
    cli.add_argument("--deps-only", action="store_true", help="Check only files packaged in the APK")
    args = cli.parse_args()
    folder = HERE / "build"
    expected = set()
    count = 0
    for digest, name, url in inputs():
        if name.startswith("deps/"):
            expected.add(folder / name)
        elif args.deps_only or (name == "everest.mp4" and not args.everest):
            continue
        stage(digest, folder / name, url, args.verify)
        count += 1
    actual = {p for p in (folder / "deps").rglob("*") if p.is_file()}
    if not expected or actual != expected:
        raise ValueError("Unexpected assets under build/deps")
    print(f"Verified {count} pinned inputs")


if __name__ == "__main__":
    main()
