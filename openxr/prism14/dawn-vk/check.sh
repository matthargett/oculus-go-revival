#!/bin/bash
# SPDX-License-Identifier: GPL-3.0-only
# Header-only host test. No headset, driver or Vulkan loader needed.
set -euo pipefail
cd "$(dirname "$0")"
: "${HYPERXR:?Set HYPERXR to the native OpenXR runtime source directory}"
: "${ANDROID_NDK_HOME:?Set ANDROID_NDK_HOME to the NDK root}"
toolchains=("$ANDROID_NDK_HOME"/toolchains/llvm/prebuilt/*/sysroot/usr/include)
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
for sub in vulkan vk_video; do ln -s "${toolchains[0]}/$sub" "$tmp/$sub"; done
"${CXX:-c++}" -std=c++17 -Wall -Wextra -Wno-missing-field-initializers \
    -I"$HYPERXR/include" -I"$tmp" test_bridge.cpp -o "$tmp/test_bridge"
"$tmp/test_bridge"
python3 -B test_prepare.py
python3 -B test_uniform.py
"${CXX:-c++}" -std=c++17 -Wall -Wextra -Werror test-extrema.cpp -o "$tmp/test-extrema"
"$tmp/test-extrema"
