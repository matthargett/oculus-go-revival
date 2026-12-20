#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-only
# Add just the verified display strategy plugin to the private health volume.
set -euo pipefail
umask 077
if [[ $# != 3 ]];then
    echo "usage: $0 display.sqfs new-display.sqfs libsdmextension.so" >&2
    exit 2
fi
src=$1
out=$2
so=$3
sha() { shasum -a 256 "$1"|cut -c1-64; }
test "$(sha "$src")" = 875c17d4b6e8666fa495631fdab74a72e53dc0a2991e1933fa3902983021f536
test "$(sha "$so")" = 3a60e35f87640bcc3981679a2f857aacd3690b7db3c7f6f7f437b000a8993e92
export LC_ALL=C
export DONOR="$so"
test ! -e "$out"
unsquashfs -processors 2 -pf - "$src" |
mksquashfs - "$out" -pf - -p 'vendor/lib64/libsdmextension.so f 0644 0 0 cat "$DONOR"' \
    -b 128K -comp gzip -processors 2 -mem 64M -no-duplicates -no-fragments -no-sparse \
    -Xcompression-level 3 -repro-time 1710659644 -no-progress -exit-on-error -xattrs -noappend
test "$(sha "$out")" = 4cd09a91c74917d743c53b5df7d0cd7df6e5a6db82bf5d024e65175b37146269
unsquashfs -cat "$out" vendor/lib64/libsdmextension.so|cmp "$so" -
