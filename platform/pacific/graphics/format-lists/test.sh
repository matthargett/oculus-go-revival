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
mkdir "$d/android"
cat >"$d/android/log.h" <<'HEADER'
enum { ANDROID_LOG_INFO,ANDROID_LOG_ERROR };
inline int __android_log_print(int,const char *,const char *,...) {return 0;}
HEADER
"${CXX:-c++}" -std=c++17 -O2 -Wall -Werror -DPACIFIC_PROVOKING_VERTEX \
    -I"$d" test-provoking.cpp -o "$d/provoking"
"$d/provoking"
"${CXX:-c++}" -std=c++17 -O2 -Wall -Werror -DPACIFIC_PROVOKING_VERTEX -DPACIFIC_BRESENHAM_TEST \
    -I"$d" test-line.cpp -o "$d/line"
"$d/line"
