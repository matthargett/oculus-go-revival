#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-only
set -eu
umask 077
[ "$#" = 2 ] || { echo "usage: build.sh framework.sqfs NEW_DIRECTORY" >&2; exit 2; }
: "${TOOL:?Set TOOL to the Android NDK toolchain bin directory}"
src=$(cd "$(dirname "$0")" && pwd)
image=$1
mkdir "$2"
out=$(cd "$2" && pwd)
work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT
# Restrict the build to the read-only activities volume. Extract only the
# four required link inputs, hash-check them and discard all copies on exit.
expected=7303bcbfc2a52eb4b1aeec48806233b5190698c481784afa37820318540c3912
[ "$(shasum -a 256 "$image" | cut -d' ' -f1)" = "$expected" ] || { echo "wrong framework" >&2; exit 1; }
for lib in libkeymint.so android.hardware.security.keymint-V3-ndk.so libbinder_ndk.so libc++.so; do
    unsquashfs -processors 2 -cat "$image" "system/lib64/$lib" >"$work/$lib"
done
(
    cd "$work"
    shasum -a 256 -c - <<'HASH'
6c9d74e05a2f396c5cc392ca8eb9eb7fcccb49e492485d5cef92f9515e6067c9  libbinder_ndk.so
2121a24ec8503f14c6475e395dd01fc4b8a89e75ae9c7ce06d0427e37edf1f25  libc++.so
5ea3b96de59b02ba328e81273f9684bcec9fa2df48825f0af0585f5f6b73e181  libkeymint.so
bc219c14a02450e4cca7baeae978c61c3d88e3ebfb7ab72bb822a20918428b4c  android.hardware.security.keymint-V3-ndk.so
HASH
    "$TOOL/aarch64-linux-android34-clang++" -std=c++17 -mcpu=kryo -O2 -Werror -Wall -Wextra \
        -fno-exceptions -fno-rtti -nostdlib++ -Wl,--build-id=none,-z,relro,-z,now \
        -o ram-keymint "$src/keymint.cpp" ./libkeymint.so ./android.hardware.security.keymint-V3-ndk.so \
        ./libbinder_ndk.so ./libc++.so -llog
    echo 'f88d155b8c46391ba0aafb578d7a8a44feadf2c2b9eeed58707069746b1131a6  ram-keymint' | shasum -a 256 -c -
    cp ram-keymint "$out/"
)
