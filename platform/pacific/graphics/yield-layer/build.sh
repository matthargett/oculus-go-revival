#!/bin/bash
# SPDX-License-Identifier: Apache-2.0
# Build VK_LAYER_GOREVIVAL_yield and its tests into ./out (or $OUT). Set one or more of:
#   ANDROID_NDK_HOME=/abs/ndk      out/android/libVkLayer_GOREVIVAL_yield.so   (arm64-v8a, for the headset)
#                                  out/android/vulkan.goyield.so   the same code as a driver module that wraps the
#                                              module named by NEXT_HAL (default /vendor/lib64/hw/vulkan.goyield-next.so)
#                                  out/android/yieldtest           the test program, to run on a headset from adb shell
#                                  out/android32/                  the layer and the module for armeabi-v7a, from the same
#                                              source (NEXT_HAL32, default /vendor/lib/hw/vulkan.goyield-next.so). An
#                                              NDK without the 32-bit libraries builds none, and an out/android32 of
#                                              an earlier build is removed.
#                                  out/android/yield-layer-helper.apk   a package without code (org.gorevival.yieldlayer)
#                                              that holds the layer, for the setting gpu_debug_layer_app. Only with
#                                              BUILD_TOOLS=/abs/sdk/build-tools/<version> (aapt2, zipalign, apksigner),
#                                              ANDROID_JAR=/abs/sdk/platforms/android-<level>/android.jar, and keytool and
#                                              zip on PATH; without them a message and no APK. HELPER_APK=1 makes a
#                                              missing tool an error.
#   HOST=1                         out/host/   the layer with its manifest, logic_test, yieldtest, gpuchunk and a
#                                              negative-control layer; needs libvulkan-dev
#   RIG_OUT=/abs/offdevice/out     out/rig/    with ANDROID_NDK_HOME: the off-device harness. RIG_OUT is the output
#                                              directory of ../driver-tests/offdevice/build.sh; its stand-in system
#                                              libraries are copied, its libvulkan.so is replaced by test/chainvk.cpp.
#                                              out/rig/shim/libpropshim.so (test/propshim.c) stands in for Android's
#                                              properties in the checks that preload it.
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
        # Nothing of an earlier build may stay: the helper package below and the checks take what is in this directory
        # for this build's.
        rm -rf "$O/android32"
        echo "android32 not built: this NDK has no $TC/sysroot/usr/lib/arm-linux-androideabi" >&2
    fi
    "$NCXX" "${test[@]}" -static-libstdc++ -I"$TESTS" test/yieldtest.cpp -lvulkan -o "$A/yieldtest"
    built=1
    # The helper package. The libraries are stored without compression and aligned to a page, so that the loader can
    # also take them from the APK itself (it lists only such entries); the package manager unpacks them as well.
    # The signing key is made here for this one build and deleted with the work directory, also when a step below
    # fails (the trap): it signs nothing else, is never kept and never committed. A build therefore cannot replace an
    # installed helper of another build: uninstall that one first. The APK is put in place only after its signature
    # has verified.
    rm -f "$A/yield-layer-helper.apk"
    BT="${BUILD_TOOLS:-}"; missing=""
    for t in aapt2 zipalign apksigner; do [[ -n "$BT" && -x "$BT/$t" ]] || missing+=" $t (BUILD_TOOLS)"; done
    [[ -f "${ANDROID_JAR:-}" ]] || missing+=" android.jar (ANDROID_JAR)"
    for t in keytool zip; do command -v "$t" > /dev/null || missing+=" $t"; done
    if [[ -z "$missing" ]]; then
        P="$A/helper-work"; rm -rf "$P"; mkdir -p "$P/lib/arm64-v8a"
        trap 'rm -rf "$P"' EXIT
        cp "$A/libVkLayer_GOREVIVAL_yield.so" "$P/lib/arm64-v8a/"
        if [[ -f "$O/android32/libVkLayer_GOREVIVAL_yield.so" ]]; then
            mkdir -p "$P/lib/armeabi-v7a"; cp "$O/android32/libVkLayer_GOREVIVAL_yield.so" "$P/lib/armeabi-v7a/"
        fi
        "$BT/aapt2" link -I "$ANDROID_JAR" --manifest helper/AndroidManifest.xml -o "$P/base.apk"
        (cd "$P" && zip -q -0 -X base.apk lib/*/libVkLayer_GOREVIVAL_yield.so)
        "$BT/zipalign" -f -p 4 "$P/base.apk" "$P/aligned.apk"
        keytool -genkeypair -keystore "$P/throwaway.keystore" -alias yield -storepass android -keypass android \
            -keyalg RSA -keysize 2048 -validity 3650 -dname "CN=Yield layer helper throwaway build key" > "$P/keytool.txt" 2>&1 ||
            { cat "$P/keytool.txt" >&2; exit 1; }
        "$BT/apksigner" sign --ks "$P/throwaway.keystore" --ks-pass pass:android --out "$P/signed.apk" "$P/aligned.apk"
        "$BT/apksigner" verify "$P/signed.apk"
        mv "$P/signed.apk" "$A/yield-layer-helper.apk"
        rm -rf "$P"; trap - EXIT
    elif [[ "${HELPER_APK:-0}" == 1 ]]; then
        echo "helper APK asked for (HELPER_APK=1) and not built: missing$missing" >&2; exit 1
    else
        echo "helper APK not built: missing$missing" >&2
    fi
    if [[ -n "${RIG_OUT:-}" ]]; then
        R="$O/rig"; mkdir -p "$R/lib" "$R/gen"
        for f in libcutils.so libfakekgsl.so libhardware.so liblog.so libnativewindow.so libsync.so; do cp "$RIG_OUT/lib/$f" "$R/lib/"; done
        cp "$A/libVkLayer_GOREVIVAL_yield.so" "$A/vulkan.goyield.so" "$R/lib/"
        python3 -I "$TESTS/offdevice/scripts/gen_vk.py" "$TC/sysroot/usr/include/vulkan/vulkan_core.h" "$R/gen/vk_tramp.S" "$R/gen/vk_names.inc"
        "$NCXX" -std=c++17 -O1 -g -shared -fPIC -fvisibility=hidden -fno-exceptions -fno-rtti -static-libstdc++ -Wl,-soname,libvulkan.so \
            -I"$R/gen" test/chainvk.cpp "$R/gen/vk_tramp.S" -o "$R/lib/libvulkan.so"
        cp "$A/yieldtest" "$R/yieldtest"
        mkdir -p "$R/shim"
        "$TC/bin/aarch64-linux-android${API:-28}-clang" -O1 -g -Wall -shared -fPIC -fvisibility=hidden test/propshim.c -o "$R/shim/libpropshim.so"
        "$NCXX" "${test[@]}" -static-libstdc++ "$TESTS/gpuchunk.cpp" -lvulkan -o "$R/gpuchunk"      # the repository's source, unmodified
    fi
fi
[[ $built == 1 ]] || { sed -n '3,24p' "$0"; exit 2; }
( cd "$O" && find . -path ./results -prune -o -type f \( -name '*.so' -o -name '*.apk' -o -name logic_test -o -name yieldtest -o -name gpuchunk \) -print | sort | xargs sha256sum )
