#!/bin/bash
# SPDX-License-Identifier: GPL-3.0-only
set -euo pipefail
umask 077
cd "$(dirname "$0")"
[[ $1 = /* && -s "$1/guest.keystore" ]] || exit 2
out=$1
export PATH="$JAVA_HOME/bin:$BUILD_TOOLS:$PATH"
tools=("$ANDROID_NDK_HOME"/toolchains/llvm/prebuilt/*/bin)
tool=${tools[0]}/aarch64-linux-android34-clang
glue=$ANDROID_NDK_HOME/sources/android/native_app_glue
printf '49a3cb45735a23e596711ba3127e407cd34a0ce2ed09dbd4f1d1839006b96d0f  %s\n' "$KHR_LOADER"|shasum -a 256 -c -
d=$(mktemp -d "$out/.direct.XXXXXX")
trap 'rm -r "$d"' EXIT
cp AndroidManifest.xml main.cpp vk.h guard.h "$d/"
case ${PACIFIC_SUBMIT_GUARD:-0} in
    0|1) ;;
    *) exit 2 ;;
esac
cd "$d"
abi=lib/arm64-v8a
mkdir -p "$abi"
cp "$KHR_LOADER" "$abi/libopenxr_loader.so"
"$tool" -O2 -mcpu=kryo -fPIC -c "$glue/android_native_app_glue.c" -o glue.o
"${tool}++" -std=c++17 -DPACIFIC_SUBMIT_GUARD="${PACIFIC_SUBMIT_GUARD:-0}" -O3 -mcpu=kryo -fPIC -shared -Wall -Wextra -Werror -Wno-missing-field-initializers \
    -nostdlib++ -fno-exceptions -fno-rtti -I"$glue" -I"$OPENXR_INCLUDE" main.cpp glue.o -L"$abi" \
    -lvulkan -lEGL -lGLESv3 -lopenxr_loader -landroid -llog -lm -Wl,--no-undefined,-s,-soname,libdirect.so -o "$abi/libdirect.so"
aapt2 link -I "$ANDROID_JAR" --manifest AndroidManifest.xml -o base.apk
zip -q base.apk lib/arm64-v8a/*.so
zipalign -f -p 4 base.apk aligned.apk
apksigner sign --ks "$out/guest.keystore" --ks-pass pass:android --out "$out/direct.apk" aligned.apk
apksigner verify "$out/direct.apk"
