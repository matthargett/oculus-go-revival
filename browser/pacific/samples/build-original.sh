#!/usr/bin/env bash
# SPDX-License-Identifier: BSD-3-Clause
set -euo pipefail
: "${TOOL:?NDK LLVM bin directory}" "${FFSRC:?FFmpeg source tree}" "${FFBUILD:?FFmpeg ARM64 build tree}"
"$TOOL/aarch64-linux-android25-clang++" -std=c++17 -shared -fPIC -mcpu=kryo -O3 \
  -static-libstdc++ -fvisibility=hidden -Wl,-s -Wl,--no-undefined -Wl,-Bsymbolic \
  -Wl,--exclude-libs,ALL -idirafter "$FFSRC" -idirafter "$FFBUILD" original-stream.cpp \
  "$FFBUILD/libavformat/libavformat.a" "$FFBUILD/libavcodec/aom_film_grain.o" \
  "$FFBUILD/libavcodec/libavcodec.a" \
  "$FFBUILD/libavutil/libavutil.a" -llog -lm -o "$1"
