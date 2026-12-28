#!/bin/bash
# SPDX-License-Identifier: Apache-2.0
# Build the fake-KGSL environment: stand-in Android libraries, the fake kernel preload,
# the Vulkan loader stand-in, and the unmodified bindseq test from the repository.
set -euo pipefail
W="$(cd "$(dirname "$0")" && pwd)"
NDK="${ANDROID_NDK_HOME:?Android NDK (r28c was used)}"
TC="$NDK/toolchains/llvm/prebuilt/linux-x86_64"
CC="$TC/bin/aarch64-linux-android28-clang"; CXX="$TC/bin/aarch64-linux-android28-clang++"
KHDR="${KGSL_UAPI:?directory holding the kernel UAPI header msm_kgsl.h}"
TESTS="${TESTS:-$(dirname "$W")}"
O="${OUT:-$W/out}"; L="$O/lib"; G="$O/gen"
mkdir -p "$L" "$G"

# stand-in system libraries (sonames must match what the driver asks for)
s="$W/src/stubs"
"$CC" -O1 -shared -fPIC -Wl,-soname,libcutils.so "$s/cutils.c" -o "$L/libcutils.so"
"$CC" -O1 -shared -fPIC -Wl,-soname,liblog.so -Wl,--version-script="$s/log.map" "$s/log.c" -o "$L/liblog.so"
"$CC" -O1 -shared -fPIC -Wl,-soname,libhardware.so "$s/hardware.c" -o "$L/libhardware.so"
"$CC" -O1 -shared -fPIC -Wl,-soname,libnativewindow.so -Wl,--version-script="$s/nativewindow.map" "$s/nativewindow.c" -o "$L/libnativewindow.so"
"$CC" -O1 -shared -fPIC -Wl,-soname,libsync.so "$s/sync.c" -o "$L/libsync.so"

# fake kernel layer
grep -o '^#define IOCTL_KGSL_[A-Z0-9_]*' "$KHDR/msm_kgsl.h" | awk '{print "N(" $2 ")"}' | sort -u > "$G/ioctl_names.inc"
cp "$KHDR/msm_kgsl.h" "$G/msm_kgsl.h"     # only this header: the directory would shadow libc headers
"$CC" -O1 -g -shared -fPIC -Wall -I"$G" "$W/src/fakekgsl.c" -ldl -o "$L/libfakekgsl.so"

# Vulkan loader stand-in
python3 -I "$W/scripts/gen_vk.py" "$TC/sysroot/usr/include/vulkan/vulkan_core.h" "$G/vk_tramp.S" "$G/vk_names.inc"
"$CXX" -std=c++17 -O1 -g -shared -fPIC -fvisibility=hidden -fno-exceptions -fno-rtti -static-libstdc++ -Wl,-soname,libvulkan.so \
    -I"$G" "$W/src/vkshim.cpp" "$G/vk_tramp.S" -o "$L/libvulkan.so"

# tests: repository sources, unmodified
flags=(-std=c++17 -O2 -g -Wall -Wno-unused-function -static-libstdc++)
"$CXX" "${flags[@]}" "$TESTS/bindseq.cpp" -lvulkan -o "$O/bindseq"
"$CXX" "${flags[@]}" "$TESTS/vkcaps.cpp" -lvulkan -o "$O/vkcaps" || echo "vkcaps build failed (optional)"
"$CXX" "${flags[@]}" "$TESTS/gpuchunk.cpp" -lvulkan -o "$O/gpuchunk" || echo "gpuchunk build failed (optional)"
# the same test with extra same-stage cases: repository source + bindseq-samestage.patch, built outside the repository
patch -s -o "$G/bindseq_samestage.cpp" "$TESTS/bindseq.cpp" "$W/bindseq-samestage.patch"
"$CXX" "${flags[@]}" -I"$TESTS" "$G/bindseq_samestage.cpp" -lvulkan -o "$O/bindseq-samestage"
if [[ "${HOSTCHECK:-0}" == 1 ]]; then   # optional: PC build for the validation layers (needs libvulkan-dev)
    c++ -std=c++17 -O2 -g -Wall -Wno-unused-function -I"$TESTS" "$G/bindseq_samestage.cpp" -lvulkan -o "$O/bindseq-samestage-host"
fi
"$CC" -O1 "$W/src/hello.c" -o "$O/hello" -ldl
( cd "$O" && sha256sum bindseq bindseq-samestage lib/*.so )
