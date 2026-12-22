#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-only
set -euo pipefail
umask 077
here=$(cd "$(dirname "$0")" && pwd)
tools=("${ANDROID_NDK_HOME:?}"/toolchains/llvm/prebuilt/*/bin)
out=${1:?Supply a path for the private sampler executable}
"${tools[0]}/aarch64-linux-android25-clang" -std=gnu11 -mcpu=kryo -Os -fvisibility=hidden \
    -Wall -Wextra -Werror -fPIE -pie "$here/reader.c" -o "$out"
"${tools[0]}/llvm-strip" --strip-unneeded "$out"
