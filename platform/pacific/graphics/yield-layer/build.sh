#!/bin/bash
# SPDX-License-Identifier: Apache-2.0
# Build VK_LAYER_GOREVIVAL_yield and its tests into ./out (or $OUT). Set one or more of:
#   ANDROID_NDK_HOME=/abs/ndk      out/android/libVkLayer_GOREVIVAL_yield.so   (arm64-v8a, for the headset)
#                                  out/android/vulkan.goyield.so   the same code as a driver module that wraps the
#                                              module named by NEXT_HAL (default /vendor/lib64/hw/vulkan.goyield-next.so)
#                                  out/android/yieldtest           the test program, to run on a headset from adb shell
#                                  out/android32/                  the layer and the module for armeabi-v7a, from the same
#                                              source (NEXT_HAL32, default /vendor/lib/hw/vulkan.goyield-next.so)
#   HOST=1                         out/host/   the layer with its manifest, logic_test, yieldtest, gpuchunk and a
#                                              negative-control layer; needs libvulkan-dev
#   RIG_OUT=/abs/offdevice/out     out/rig/    with ANDROID_NDK_HOME: the off-device harness. RIG_OUT is the output
#                                              directory of ../driver-tests/offdevice/build.sh; its stand-in system
#                                              libraries are copied, its libvulkan.so is replaced by test/chainvk.cpp.
#   API=28                         Android API level to build for (28 runs on the rig's Android 9 root and on the headset)
# test/run-tests.sh runs what was built.
set -euo pipefail
cd "$(dirname "$0")"
O="${OUT:-$PWD/out}"; TESTS="$PWD/../driver-tests"
layer=(-std=c++17 -O2 -g -Wall -fPIC -shared -fvisibility=hidden -fno-exceptions -fno-rtti -Wl,-Bsymbolic -Wl,--no-undefined)
test=(-std=c++17 -O2 -g -Wall -Wno-unused-function)
built=0

if [[ "${HOST:-0}" == 1 ]]; then
    H="$O/host"; mkdir -p "$H/negative"
    "${CXX:-c++}" "${layer[@]}" yield_layer.cpp -o "$H/libVkLayer_GOREVIVAL_yield.so"
    cp VkLayer_GOREVIVAL_yield.json "$H/"
    # the same layer without its query reset: the validation layers must object, which shows they see the layer's calls
    "${CXX:-c++}" "${layer[@]}" -DGOYIELD_NEGATIVE_CONTROL yield_layer.cpp -o "$H/negative/libVkLayer_GOREVIVAL_yield.so"
    cp VkLayer_GOREVIVAL_yield.json "$H/negative/"
    "${CXX:-c++}" "${test[@]}" -pthread test/logic_test.cpp -o "$H/logic_test"
    "${CXX:-c++}" "${test[@]}" -pthread -I"$TESTS" test/yieldtest.cpp -lvulkan -o "$H/yieldtest"
    "${CXX:-c++}" "${test[@]}" "$TESTS/gpuchunk.cpp" -lvulkan -o "$H/gpuchunk"
    built=1
fi

if [[ -n "${ANDROID_NDK_HOME:-}" ]]; then
    TC="$ANDROID_NDK_HOME/toolchains/llvm/prebuilt/linux-x86_64"
    NCXX="$TC/bin/aarch64-linux-android${API:-28}-clang++"
    A="$O/android"
    # The C++ library is linked in statically (a layer in /data/local/debug/vulkan is opened outside the application's
    # linker namespace and cannot use libc++_shared); --exclude-libs keeps its symbols out of the dynamic symbol table,
    # which then holds the names the loader looks up and nothing else.
    android() {   # android COMPILER OUTDIR [next module, when not the source's default]
        local cxx=$1 dir=$2 next=()
        [[ -z "${3:-}" ]] || next=(-DGOYIELD_NEXT_HAL="\"$3\"")
        mkdir -p "$dir"
        "$cxx" "${layer[@]}" -static-libstdc++ -Wl,--exclude-libs,ALL -Wl,-soname,libVkLayer_GOREVIVAL_yield.so yield_layer.cpp -llog \
            -o "$dir/libVkLayer_GOREVIVAL_yield.so"
        "$cxx" "${layer[@]}" -static-libstdc++ -Wl,--exclude-libs,ALL -Wl,-soname,vulkan.goyield.so -DGOYIELD_HAL "${next[@]}" yield_layer.cpp -llog -ldl \
            -o "$dir/vulkan.goyield.so"
    }
    android "$NCXX" "$A" "${NEXT_HAL:-}"
    if [[ -d "$TC/sysroot/usr/lib/arm-linux-androideabi" ]]; then
        android "$TC/bin/armv7a-linux-androideabi${API:-28}-clang++" "$O/android32" "${NEXT_HAL32:-}"
    else
        echo "android32 not built: this NDK has no $TC/sysroot/usr/lib/arm-linux-androideabi" >&2
    fi
    "$NCXX" "${test[@]}" -static-libstdc++ -I"$TESTS" test/yieldtest.cpp -lvulkan -o "$A/yieldtest"
    built=1
    if [[ -n "${RIG_OUT:-}" ]]; then
        R="$O/rig"; mkdir -p "$R/lib" "$R/gen"
        for f in libcutils.so libfakekgsl.so libhardware.so liblog.so libnativewindow.so libsync.so; do cp "$RIG_OUT/lib/$f" "$R/lib/"; done
        cp "$A/libVkLayer_GOREVIVAL_yield.so" "$A/vulkan.goyield.so" "$R/lib/"
        python3 -I "$TESTS/offdevice/scripts/gen_vk.py" "$TC/sysroot/usr/include/vulkan/vulkan_core.h" "$R/gen/vk_tramp.S" "$R/gen/vk_names.inc"
        "$NCXX" -std=c++17 -O1 -g -shared -fPIC -fvisibility=hidden -fno-exceptions -fno-rtti -static-libstdc++ -Wl,-soname,libvulkan.so \
            -I"$R/gen" test/chainvk.cpp "$R/gen/vk_tramp.S" -o "$R/lib/libvulkan.so"
        cp "$A/yieldtest" "$R/yieldtest"
        "$NCXX" "${test[@]}" -static-libstdc++ "$TESTS/gpuchunk.cpp" -lvulkan -o "$R/gpuchunk"      # the repository's source, unmodified
    fi
fi
[[ $built == 1 ]] || { sed -n '3,16p' "$0"; exit 2; }
( cd "$O" && find . -path ./results -prune -o -type f \( -name '*.so' -o -name logic_test -o -name yieldtest -o -name gpuchunk \) -print | sort | xargs sha256sum )
