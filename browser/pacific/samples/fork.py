#!/usr/bin/env python3
# SPDX-License-Identifier: BSD-3-Clause
"""Build or recheck the pinned optional webxr-samples integration fixture."""
import argparse
import hashlib
import json
from pathlib import Path
import shutil
import subprocess
import tempfile
import zipfile

from stage import inputs, sha256

HERE = Path(__file__).resolve().parent
LOCK = json.loads((HERE / "fork-lock.json").read_bytes())
PREFIX = "webxr-samples-6d548461574f733e2d0578deb32b6f0387735dab/"
TESTS = {"tests/packed.test.cjs", "tests/visible-ripples.test.cjs"}


def git(repo, *args):
    return subprocess.check_output(["git", "--no-replace-objects", "-C", repo, *args])


def tree(repo):
    blobs = {}
    for record in git(repo, "ls-tree", "-rz", LOCK["commit"]).split(b"\0"):
        if record:
            meta, path = record.decode().split("\t")
            mode, kind, digest = meta.split()
            if kind != "blob" or mode not in ("100644", "100755"):
                raise ValueError("Unexpected entry " + path)
            blobs[path] = digest
    return blobs


def oid(data):
    # Match the full Git blob, including its type and byte length.
    return hashlib.sha1(b"blob %d\0" % len(data) + data).hexdigest()


def verify(path, blobs):
    seen = set()
    with zipfile.ZipFile(path) as archive:
        for entry in archive.infolist():
            if not entry.filename.startswith(PREFIX):
                raise ValueError("Wrong sample prefix")
            if entry.is_dir():
                continue
            name = entry.filename[len(PREFIX):]
            data = archive.read(entry)
            if name in seen or oid(data) != blobs.get(name):
                raise ValueError("Duplicate or mismatched file " + name)
            if name in LOCK["files"] and hashlib.sha256(data).hexdigest() != LOCK["files"][name]:
                raise ValueError("Observer digest mismatch " + name)
            seen.add(name)
    if seen != blobs.keys() - TESTS or not LOCK["files"].keys() <= seen:
        raise ValueError("Archive file set does not match the pinned tree")
    print("Checked", len(seen), "files at", LOCK["commit"])


def repack(repo, blobs, source, output):
    with zipfile.ZipFile(source) as archive, zipfile.ZipFile(output, "w") as result:
        for entry in archive.infolist():
            data = archive.read(entry)
            if not entry.is_dir():
                name = entry.filename[len(PREFIX):]
                if oid(data) != blobs[name]:
                    data = git(repo, "cat-file", "blob", blobs[name])
            result.writestr(entry, data, compresslevel=6)


def main():
    cli = argparse.ArgumentParser(description=__doc__)
    cli.add_argument("repo", type=Path, help="local Git checkout containing the pinned commit")
    cli.add_argument("--verify", type=Path, help="verify an existing guest ZIP and exit")
    args = cli.parse_args()
    blobs = tree(args.repo)
    if args.verify:
        verify(args.verify, blobs)
        return
    build = HERE / "build"
    source = build / "samples.zip"
    pin = next(d for d, name, _ in inputs() if name == "samples.zip")
    if sha256(source) != pin:
        raise ValueError("Unexpected upstream ZIP")
    with tempfile.TemporaryDirectory(dir=build) as scratch:
        package = Path(scratch) / "samples"
        (package / "build").mkdir(parents=True)
        for name in ("Main.java", "AndroidManifest.xml", "build.sh", "sources.lock", "stage.py"):
            shutil.copy(HERE / name, package)
        shutil.copy(HERE.parent / "index.html", scratch)
        shutil.copy(build / "debug.keystore", package / "build")
        (package / "build/deps").symlink_to(build / "deps")
        target = Path(scratch) / "samples.zip"
        repack(args.repo, blobs, source, target)
        verify(target, blobs)
        digest = sha256(target)
        server = (HERE / "SampleServer.java").read_text()
        if server.count(pin) != 1:
            raise ValueError("Server archive pin changed")
        (package / "SampleServer.java").write_text(server.replace(pin, digest))
        subprocess.run(["bash", "build.sh"], cwd=package, check=True)
        output = build / "fork"
        output.mkdir(exist_ok=False)
        target.rename(output / target.name)
        (package / "build/WebSamples.apk").rename(output / "WebSamples.apk")
        print("Guest ZIP SHA-256", digest)


if __name__ == "__main__":
    main()
