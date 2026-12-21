#!/bin/sh
# SPDX-License-Identifier: GPL-2.0-only
set -eu
: "${CC25:?Set CC25 to the NDK aarch64-linux-android25-clang wrapper}"
src=$(dirname "$0")
"$CC25" -O2 -Wall -Werror -static -s "$src/scan.c" "$src/../lab-random.c" \
  -Wl,--wrap=arc4random_buf,--wrap=arc4random,--wrap=arc4random_uniform -o "${1:?Provide output path}"
