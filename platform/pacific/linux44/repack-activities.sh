#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-only
# Repackage the original --services --metadata volume without extracting files.
# Use the same squashfs-tools 4.7.5 and zlib as in STAGE-FRAMEWORK.md.
set -euo pipefail
export LC_ALL=C
umask 077
if [[ $# != 2 ]]; then
    echo "usage: $0 SERVICES_DIRECTORY NEW_DIRECTORY" >&2
    exit 2
fi
here=$(cd "$(dirname "$0")" && pwd)
src=$1
dst=$2
digest() { shasum -a 256 "$1" | cut -c1-64; }
if [[ $(digest "$src/framework.sqfs") != 7303bcbfc2a52eb4b1aeec48806233b5190698c481784afa37820318540c3912 ]]; then
    echo "Expected original stage_framework.py --services --metadata image" >&2
    exit 1
fi
python3 -B "$here/check_framework.py" --services --metadata "$src/framework.sqfs"
mkdir "$dst"
cp "$src/framework.json" "$dst/framework.json"
unsquashfs -processors 2 -pf - "$src/framework.sqfs" |
    mksquashfs - "$dst/framework.sqfs" -pf - -b 128K -comp gzip -processors 3 -mem 128M \
        -no-duplicates -no-fragments -no-sparse -Xcompression-level 6 -repro-time 1710659644 \
        -no-progress -exit-on-error -xattrs -noappend
python3 -B "$here/check_framework.py" --services --metadata "$dst/framework.sqfs"
if [[ $(digest "$dst/framework.sqfs") != 764990b003ae3f5907cdfc15daf53ec46d64db1eaeae9ffb57c9800975d9ab72 ]]; then
    echo "Unexpected repack digest, check tool versions" >&2
    exit 1
fi
echo "Verified compressed activity image in $dst"
