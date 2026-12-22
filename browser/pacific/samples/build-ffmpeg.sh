#!/usr/bin/env bash
# SPDX-License-Identifier: BSD-3-Clause
# Use an unpacked, unmodified FFmpeg 7.1.1 tree with an out-of-tree build.
set -euo pipefail
: "${FFSRC:?absolute FFmpeg source tree}" "${FFBUILD:?absolute build directory}"
target=()
if [[ "${1:-android}" == host ]]; then
    target+=(--disable-x86asm)
else
    : "${TOOL:?NDK LLVM bin directory}"
    target+=(--enable-cross-compile --arch=aarch64 --cpu=kryo --target-os=android
        --cc="$TOOL/aarch64-linux-android25-clang" --cxx="$TOOL/aarch64-linux-android25-clang++"
        --ar="$TOOL/llvm-ar" --nm="$TOOL/llvm-nm" --strip="$TOOL/llvm-strip"
        --ranlib="$TOOL/llvm-ranlib")
fi
mkdir -p "$FFBUILD"
cd "$FFBUILD"
"$FFSRC/configure" "${target[@]}" --disable-everything --disable-shared --enable-static \
    --enable-pic --disable-autodetect --disable-debug --disable-doc --disable-programs \
    --disable-network --disable-avfilter --disable-avdevice --disable-postproc --disable-swscale \
    --enable-demuxer=mov --enable-protocol=file --enable-decoder=h264,aac --enable-parser=h264,aac \
    --disable-swresample
# h2645_sei.o has a timed film grain reference even in this AVC-only build.
make -j4 libavformat/libavformat.a libavcodec/libavcodec.a libavcodec/aom_film_grain.o libavutil/libavutil.a
