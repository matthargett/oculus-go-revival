#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-only
set -eu
: "${ANDROID_NDK_HOME:?}" "${HYPERXR:?}" "${SCENE:?path to openxr/scene with full-eyes/}"
if [ "$#" != 2 ]; then
    echo "usage: $0 extracted-vulkan-arm64-v8a output" >&2
    exit 2
fi
llvm=("$ANDROID_NDK_HOME"/toolchains/llvm/prebuilt/*/bin)
"$llvm/aarch64-linux-android25-clang++" -O3 -std=c++17 -mcpu=kryo -nostdlib++ -fno-exceptions -fno-rtti \
    -Wall -Wextra -Werror -I"$SCENE" -I"$SCENE/full-eyes" -I"$HYPERXR/include" \
    "$(dirname "$0")"/vulkan-provider.cpp -L"$1" -lprism -lgo_vk -lm -Wno-missing-field-initializers \
    -Wl,--dynamic-linker=/data/local/tmp/go-bionic/linker64 \
    -Wl,--export-dynamic-symbol=xrGetInstanceProcAddr,--export-dynamic-symbol=xrEnumerateSwapchainImages \
    -o "$2"
"$llvm/llvm-readelf" -d "$2" | grep -F 'Shared library: [libprism.so]'
"$llvm/llvm-readelf" -l "$2" | grep -F 'interpreter: /data/local/tmp/go-bionic/linker64]'
exports=$("$llvm/llvm-nm" -D --defined-only "$2" | awk '{print $NF}')
if [ "$exports" != "$(printf '%s\n' xrEnumerateSwapchainImages xrGetInstanceProcAddr)" ]; then
    echo "unexpected dynamic exports" >&2
    exit 1
fi
