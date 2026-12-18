#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-only
set -eu
: "${ANDROID_NDK_HOME:?}" "${HYPERXR:?}" "${SCENE:?path to openxr/scene}"
if [[ $# -ne 2 && ( $# -ne 3 || ${3:-} != --motion ) ]]; then
    echo "usage: build-render.sh APK_DIRECTORY NEW_APPTEST_DIRECTORY [--motion]" >&2
    exit 2
fi
flags=(-std=c++17)
if [[ $# == 3 ]]; then flags+=(-DPRISM_MOTION); fi
src=$1
dst=$2
here=$(cd "$(dirname "$0")" && pwd)
bash "$here/build.sh" "$src" "$dst"
llvm=("$ANDROID_NDK_HOME"/toolchains/llvm/prebuilt/*/bin)
work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT
for backend in gles vulkan; do
    if [[ $backend == gles ]]; then
        package=gles
        libs=(-lprism -lEGL -lGLESv3)
    else
        package=pixel
        # System Vulkan must resolve first. The app still has a DT_NEEDED
        # reference to its original Go compatibility library.
        libs=(-lvulkan -lprism)
    fi
    unzip -p "$dst/prism-$package.apk" lib/arm64-v8a/libprism.so >"$work/libprism.so"
    "$llvm/aarch64-linux-android34-clang++" "${flags[@]}" -O3 -mcpu=kryo -nostdlib++ \
        -fno-exceptions -fno-rtti -I"$SCENE" -I"$SCENE/full-eyes" -I"$HYPERXR/include" \
        -Wall -Wextra -Werror -Wno-missing-field-initializers \
        "$SCENE/full-eyes/apk/$backend-provider.cpp" -L"$work" -Wl,--no-as-needed "${libs[@]}" -ldl -lm \
        -Wl,--export-dynamic-symbol=xrGetInstanceProcAddr,--export-dynamic-symbol=xrEnumerateSwapchainImages \
        -o "$dst/run-$backend"
done
mv "$dst/run" "$dst/entry"
if [[ $# == 3 ]]; then
    cp "$here/../motion/run" "$dst/run"
else
    printf '%s\n' 'exec /system/bin/sh /data/local/tmp/apptest/entry --render' >"$dst/run"
fi
chmod 0444 "$dst/run"
chmod 0555 "$dst/run-gles" "$dst/run-vulkan"
