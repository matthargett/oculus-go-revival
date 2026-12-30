#!/bin/bash
# SPDX-License-Identifier: Apache-2.0
# Build the driver tests for the headset (arm64 Android) into ./out.
#   ANDROID_NDK_HOME=/path/to/ndk ./build.sh
# With HOST=1, build for this machine instead (needs libvulkan-dev); used to check the tests
# against a desktop driver and the validation layers.
set -euo pipefail
cd "$(dirname "$0")"
mkdir -p out
flags=(-std=c++17 -O2 -g -Wall -Wno-unused-function)
if [[ "${HOST:-0}" == 1 ]]; then
    for t in bindseq boundsprobe vkcaps gpuchunk shaderlen; do "${CXX:-c++}" "${flags[@]}" "$t.cpp" -lvulkan -o "out/$t-host"; done
    "${CXX:-c++}" "${flags[@]}" -DNEGATIVE_CONTROL bindseq.cpp -lvulkan -o out/bindseq-negative-host
else
    tools=("$ANDROID_NDK_HOME"/toolchains/llvm/prebuilt/*/bin)
    for t in bindseq boundsprobe vkcaps gpuchunk shaderlen; do
        "${tools[0]}/aarch64-linux-android28-clang++" "${flags[@]}" -static-libstdc++ "$t.cpp" -lvulkan -o "out/$t"
    done
    # Android only: hardware buffers have no desktop equivalent, so this one has no host build.
    "${tools[0]}/aarch64-linux-android28-clang++" "${flags[@]}" -static-libstdc++ ahbprobe.cpp \
        -lvulkan -lEGL -lGLESv3 -lnativewindow -o out/ahbprobe
fi
( cd out && sha256sum * )
