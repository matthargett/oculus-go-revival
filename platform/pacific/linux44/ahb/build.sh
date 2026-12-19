#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-only
set -eu
: "${ANDROID_NDK_HOME:?}"
llvm=("$ANDROID_NDK_HOME"/toolchains/llvm/prebuilt/*/bin)
"$llvm/aarch64-linux-android34-clang" -O3 -mcpu=kryo -std=c11 -Wall -Wextra -Werror \
    "$(dirname "$0")/ahb-gl.c" -lEGL -landroid -lGLESv3 -o "${1:-ahb-gl}"
