#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-only
set -euo pipefail
umask 077
[[ $# == 3 ]] || { echo "usage: build.sh framework.sqfs vendor.img NEW_DIRECTORY" >&2; exit 2; }
: "${TOOL:?Set TOOL to the NDK LLVM toolchain bin directory}"
src=$(cd "$(dirname "$0")" && pwd)
out=$3
mkdir "$out"
work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT
module=android.hardware.sensors@1.0-impl.so
python3 -B "$src/inputs.py" "$2" "$work"
for lib in android.hardware.sensors@1.0.so libhidlbase.so; do
    unsquashfs -processors 2 -cat "$1" "system/lib64/$lib" >"$work/$lib"
done
(
    cd "$work"
    shasum -a 256 -c - <<'HASH'
82d8023e8796d35e778a35a38df2c4bfd1d2b2882abe2676d2548def0b2fc83b  android.hardware.sensors@1.0.so
b001f8e5e7962e1f0c201d70e1ea8d3c58334e4fdbc4f42856320a4a44f4b12a  libhidlbase.so
HASH
    "$TOOL/aarch64-linux-android34-clang++" -std=gnu++17 -mcpu=kryo -O2 -Wall -Werror \
        -fno-exceptions -fno-rtti -static-libstdc++ -Iheaders -I"$src/../../../../openxr/prism14" \
        -Wl,-s,--exclude-libs,ALL,--export-dynamic-symbol=hw_get_module,-z,relro,-z,now \
        -o pacific-sensors "$src/hal.cpp" ./android.hardware.sensors@1.0.so ./libhidlbase.so -llog -ldl
    echo 'ac197b62a0a230eb8ad452a4dd0559fbd18b457df559b780c3782a6d463d9144  pacific-sensors' | shasum -a 256 -c -
)
cp "$work/pacific-sensors" "$work/$module" "$out/"
