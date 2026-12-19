#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""Generate the merged lab linker config from existing read-only templates."""
from pathlib import Path
import sys

HERE = Path(__file__).parent

def framework_sphal(ld):
    match = b"additional.namespaces = "
    if ld.count(match) != 1 or b"namespace.sphal." in ld:
        raise ValueError("unexpected framework linker config")
    ld = ld.replace(match, match + b"sphal,", 1)
    return (b"dir.framework = /data/local/tmp\n" + ld.rstrip() + b"\n" +
            (HERE/"sphal-ld.config.txt").read_bytes())

if __name__ == "__main__":
    ld = framework_sphal(Path(sys.argv[1]).read_bytes())
    sys.stdout.buffer.write(b"dir.vendor = /vendor/bin/hw\n" + ld +
                            (HERE/"vendor-ld.config.txt").read_bytes())
