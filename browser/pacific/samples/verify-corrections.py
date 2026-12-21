#!/usr/bin/env python3
# SPDX-License-Identifier: BSD-3-Clause
"""Offline control checks against the complete verified sample archive."""
import hashlib
import json
import os
from pathlib import Path
import subprocess
import sys
import tempfile
import zipfile

from stage import inputs, sha256


def main():
    here = Path(__file__).resolve().parent
    source = Path(sys.argv[1]) if len(sys.argv) == 2 else here / "build/samples.zip"
    pin = next(d for d, name, _ in inputs() if name == "samples.zip")
    if sha256(source) != pin:
        raise ValueError("Unexpected upstream archive")
    fixes = json.loads((here / "fixes.json").read_text())
    prefix = "webxr-samples-6d548461574f733e2d0578deb32b6f0387735dab/"
    with zipfile.ZipFile(source) as archive, tempfile.TemporaryDirectory() as tmp:
        for name, correction in fixes.items():
            body = archive.read(prefix + name)
            if hashlib.sha256(body).hexdigest() != correction["before"]:
                raise ValueError("Original digest mismatch")
            doc = body.decode("utf-8")
            for before, after in correction["edits"]:
                if doc.count(before) != 1:
                    raise ValueError("Unexpected source context")
                doc = doc.replace(before, after)
            if hashlib.sha256(doc.encode()).hexdigest() != correction["after"]:
                raise ValueError("Corrected digest mismatch")
            (Path(tmp) / Path(name).name).write_bytes(body)
            (Path(tmp) / ("after-" + Path(name).name)).write_bytes(doc.encode())
        subprocess.run(["javac", "--release", "8", "-d", tmp, "SampleServer.java", "FixSource.java"],
                       check=True, cwd=here)
        subprocess.run(["java", "-cp", tmp, "org.gorevival.websamples.FixSource", tmp],
                       check=True, cwd=here)
        subprocess.run(["node", "--test", "verify-fixes.mjs", "verify-control.mjs"],
                       check=True, cwd=here, env={**os.environ, "SAMPLE_RESPONSES": tmp})


if __name__ == "__main__":
    main()
