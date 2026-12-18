#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-only
set -eu
cd "$(dirname "$0")"
: "${TOOL:?Set TOOL to the Android NDK toolchain bin directory}"
echo '6c9d74e05a2f396c5cc392ca8eb9eb7fcccb49e492485d5cef92f9515e6067c9  libbinder_ndk.so' | shasum -a 256 -c -
"$TOOL/aarch64-linux-android34-clang" -std=gnu11 -O2 -mcpu=kryo -Wall -Wextra -Werror \
  -Wl,-z,relro,-z,now -Wl,--build-id=none -o ram-vold ram-vold.c ./libbinder_ndk.so -llog
"$TOOL/llvm-readelf" -d ram-vold | grep NEEDED
shasum -a 256 ram-vold
