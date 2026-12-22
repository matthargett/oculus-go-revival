#!/usr/bin/env python3
# SPDX-License-Identifier: BSD-3-Clause
"""Offline control checks against the complete verified sample archive."""
import hashlib
import json
import os
import re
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
        inventory = {name for name in (here / "pages.txt").read_text().splitlines()
                     if re.search(br"multiview|view[-_ ]?instanc", archive.read(prefix + name), re.I)}
        if inventory != {"tests/sponza.html", "layers-samples/proj-multiview.html",
                         "layers-samples/input-selection-spacewarp.html",
                         "webgpu/input-selection-benchmark.html"}:
            raise ValueError("Unexpected multiview sample inventory")
        for name in ("js/render/core/renderer.js", "js/render/core/renderer-gpu.js",
                     "js/webxr-sample-app.js", "js/render/geometry/primitive-stream.js",
                     "tests/sponza.html",
                     "layers-samples/input-selection-spacewarp.html",
                     "webgpu/input-selection-benchmark.html"):
            (Path(tmp) / Path(name).name).write_bytes(archive.read(prefix + name))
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
        subprocess.run(["node", "--test", "verify-fixes.mjs", "verify-control.mjs",
                        "packed.test.mjs", "lod.test.mjs", "queue.test.mjs",
                        "gpu-sustain.test.mjs", "gpu-workload.test.mjs", "gpu-pass.test.mjs",
                        "reuse-draws.test.mjs", "local-depth.test.mjs"],
                       check=True, cwd=here, env={**os.environ, "SAMPLE_RESPONSES": tmp})


if __name__ == "__main__":
    main()
