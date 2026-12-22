#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-only
# Local-only host build. Never issue a device command or modify the kernel output.
set -eu
umask 077
if [[ $# -ne 7 ]]; then
    echo "usage: $0 LAB OUT TREE CC25 ORIGINAL_BOOT GO_VENDOR_FIRMWARE NEW_DIR" >&2
    exit 2
fi
lab=$1 out=$2 tree=$3 cc=$4 boot=$5 fw=$6 dest=$7
here=$(cd "$(dirname "$0")" && pwd)
mkdir "$dest"
dest=$(cd "$dest" && pwd)
export TMPDIR="$dest"
python3 -B "$here/relink.py" "$out" "$cc" "$dest/baseline"
python3 -B "$here/relink.py" "$out" "$cc" "$dest/query" --extra
python3 -B "$here/pack.py" "$lab" "$dest/query" "$tree" "$cc" "$boot" "$fw" "$dest/direct.img"
python3 -B "$here/verify.py" "$lab" "$out" "$dest/query" "$dest/direct.img"
