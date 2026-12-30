#!/usr/bin/env python3
"""Fetch the files named in a lock file into a build directory.

Each lock line is `sha256 name url`. A file already present with the right
hash is kept, so a second run needs no network. The URLs ask the AOSP
source browser for base64 text, which is what it serves for raw files.
"""
import base64
import hashlib
import pathlib
import sys
import time
import urllib.request


def fetch(url):
    # The source browser answers 429 or 503 under load.
    for attempt in range(5):
        try:
            with urllib.request.urlopen(url, timeout=60) as response:
                return response.read()
        except OSError as error:
            last = error
            time.sleep(2 * (attempt + 1))
    raise SystemExit(f"fetch failed: {url}: {last}")


def main():
    if len(sys.argv) != 3:
        raise SystemExit("usage: fetch.py LOCK OUTDIR")
    lock, out = pathlib.Path(sys.argv[1]), pathlib.Path(sys.argv[2])
    out.mkdir(parents=True, exist_ok=True)
    fetched = 0
    for line in lock.read_text().splitlines():
        if not line or line.startswith("#"):
            continue
        digest, name, url = line.split()
        if "/" in name or name.startswith("."):
            raise SystemExit(f"bad name in lock: {name}")
        path = out / name
        if path.is_file() and hashlib.sha256(path.read_bytes()).hexdigest() == digest:
            continue
        body = fetch(url)
        if url.endswith("?format=TEXT"):
            body = base64.b64decode(body, validate=True)
        got = hashlib.sha256(body).hexdigest()
        if got != digest:
            raise SystemExit(f"hash mismatch: {name}: got {got}, lock says {digest}")
        path.write_bytes(body)
        fetched += 1
    print(f"cts: {fetched} fetched, lock satisfied")


main()
