#!/bin/bash
# SPDX-License-Identifier: Apache-2.0
set -eu
cd "$(dirname "$0")"
d=$(mktemp -d)
trap 'rm -rf "$d"' EXIT
headers=("$ANDROID_NDK_HOME"/toolchains/llvm/prebuilt/*/sysroot/usr/include)
ln -s "${headers[0]}/vulkan" "$d/vulkan"
ln -s "${headers[0]}/vk_video" "$d/vk_video"
"${CXX:-c++}" -std=c++17 -O2 -Wall -Werror -I"$d" test-query.cpp -o "$d/test"
"$d/test"
