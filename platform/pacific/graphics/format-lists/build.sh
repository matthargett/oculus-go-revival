#!/bin/bash
# SPDX-License-Identifier: Apache-2.0
set -euo pipefail
umask 077
base="$(cd "$(dirname "$0")" && pwd)"
src=$1
out=$2
extra=()
if [[ $# == 3 && "$3" == "--bresenham-test" ]]; then
    extra=(-DPACIFIC_PROVOKING_VERTEX -DPACIFIC_BRESENHAM_TEST)
elif [[ $# == 2 || ( $# == 3 && "$3" == "--provoking-vertex" ) ]]; then
    extra=(-DPACIFIC_PROVOKING_VERTEX)
elif [[ $# != 3 || "$3" != "--no-provoking-vertex" ]]; then
    echo 'Expected input, output and optional --no-provoking-vertex' >&2
    exit 2
fi
tools=("$ANDROID_NDK_HOME"/toolchains/llvm/prebuilt/*/bin)
sha() { shasum -a 256 "$1"|cut -c1-64; }
test "$(sha "$src")" = 4cd09a91c74917d743c53b5df7d0cd7df6e5a6db82bf5d024e65175b37146269
test ! -e "$out"
d=$(mktemp -d)
trap 'rm -rf "$d"' EXIT
export LC_ALL=C
export HAL="$d/hal.so"
"${tools[0]}/aarch64-linux-android34-clang++" ${extra[@]+"${extra[@]}"} -std=c++17 -O2 -Wall -Werror -fvisibility=hidden \
  -fno-exceptions -fno-rtti -static-libstdc++ -shared -fPIC "$base/hal.cpp" -llog -ldl \
  -Wl,--no-undefined,-s,-soname,libpacific_formats.so -o "$HAL"
unsquashfs -processors 2 -pf "$d/old" "$src"
python3 - "$d/old" <<'PY'
from pathlib import Path
import sys
p=Path(sys.argv[1])
prefix,sep,data=p.read_bytes().partition(b'# START OF DATA')
old=b'vendor/lib64/hw/vulkan.msm8996.so '
assert sep and prefix.count(old)==2
p.write_bytes(prefix.replace(old,b'vendor/lib64/hw/vulkan.pacific-original.so ')+sep+data)
PY
mksquashfs - "$out" -pf "$d/old" -p 'vendor/lib64/hw/vulkan.msm8996.so f 0644 0 0 cat "$HAL"' \
    -p 'vendor/lib64/hw/vulkan.msm8996.so x security.selinux=0tu:object_r:same_process_hal_file:s0\000' \
    -b 128K -comp gzip -processors 2 -mem 64M -no-duplicates -no-fragments -no-sparse \
    -Xcompression-level 3 -repro-time 1710659644 -no-progress -exit-on-error -xattrs -noappend
unsquashfs -cat "$out" vendor/lib64/hw/vulkan.msm8996.so |cmp "$HAL" -
unsquashfs -cat "$out" vendor/lib64/hw/vulkan.pacific-original.so >"$d/icd"
test "$(sha "$d/icd")" = f6458b294b40e0d60cb89b831207969896e7082d074b357b9705543526997075
shasum -a 256 "$out"
