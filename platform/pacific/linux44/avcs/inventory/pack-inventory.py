#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""Run the AVCS packaging tool with an optional passive ASoC component inventory."""
import shutil
from pathlib import Path
import subprocess
import sys
import tempfile

here = Path(__file__).resolve().parent
base = here.parent
with tempfile.TemporaryDirectory() as tmp:
    work = Path(tmp)
    shutil.copy(base / "pack.py", work / "pack.py")
    code = (base / "avcs-worker.h").read_text()
    marker = '        return 0;'
    if code.count(marker) != 1:
        raise SystemExit("AVCS worker changed, refusing unchecked transformation")
    code = code.replace(marker, '''        int rc = asoc_inventory();
        report("asoc inventory rc=%d", rc);
        return rc;''')
    (work / "avcs-worker.h").write_text((here / "asoc-inventory.h").read_text() + code)
    subprocess.run([sys.executable, "-B", work / "pack.py", *sys.argv[1:]], check=True)
