#!/bin/sh
# SPDX-License-Identifier: GPL-2.0-only
set -eu
: "${CC25:?absolute NDK path to aarch64-linux-android25-clang}"
: "${SHADER_TOOLS:?absolute path to glslc and spirv-val directory}"
: "${HYPERXR:?native/openxr-runtime with Khronos headers}"
here=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
src=$(dirname "$here")
out=${1:?supply an output directory}
mkdir -p "$out/build"
# Keep generated shader inputs local to this build, regardless of APK build state.
cp "$src"/gles.cpp "$src"/shaders.py "$src"/*.glsl "$out/"
(cd "$out" && python3 shaders.py "$SHADER_TOOLS")
"${CC25}++" -std=c++17 -O3 -mcpu=kryo -fPIE -pie -nostdlib++ \
    -Wall -Wextra -Werror -Wno-missing-field-initializers \
    -ffunction-sections -fdata-sections -fno-rtti -fno-exceptions \
    -I"$out" -I"$src" -I"$HYPERXR/include" \
    -Wl,--gc-sections,--no-undefined,-s,--as-needed,--wrap=__android_log_print \
    "$here/probe.cpp" -lEGL -lGLESv3 -o "$out/go-gles"
