#!/bin/bash
# SPDX-License-Identifier: Apache-2.0
set -euo pipefail
cd "$(dirname "$0")"
umask 077
: "${ANDROID_NDK_HOME:?}" "${JAVA_HOME:?}" "${BUILD_TOOLS:?}" "${ANDROID_JAR:?}"
tools=("$ANDROID_NDK_HOME"/toolchains/llvm/prebuilt/*/bin)
bin=${tools[0]}
d=$(mktemp -d "$PWD/.layers.XXXXXX")
trap 'rm -rf "$d"' EXIT
mkdir -p "$d/lib/arm64-v8a" "$d/classes"
python3 -B shaders.py "$d" >"$d/shaders.h"
extra=()
apk=monado.apk
case ${PACIFIC_MONADO_PROFILE:-0} in
    0) ;;
    1)
        : "${REPO:?}" "${PACIFIC_MESH:?Private v6 calibration required}"
        apk=profile.apk
        mkdir -p "$d/xrt"
        # Standalone equivalent of the Monado Android CMake header for these public types.
        printf '#pragma once\n#define XRT_FEATURE_AHARDWARE_BUFFER\n' >"$d/xrt/xrt_config_android.h"
        python3 -B "$REPO/openxr/prism14/lens.py" "$PACIFIC_MESH" "$d/lens.h"
        extra=(-DPACIFIC_MONADO_PROFILE -I"$MONADO/src/xrt/include" -I"$REPO/openxr/prism14" profile/check.cpp)
        ;;
    *) echo 'PACIFIC_MONADO_PROFILE must be 0 or 1' >&2; exit 2 ;;
esac
case ${PACIFIC_MONADO_SENSORS:-0} in
    0) ;;
    1)
        [[ "$apk" == profile.apk ]] || { echo "Sensor queue probe requires PACIFIC_MONADO_PROFILE=1" >&2; exit 2; }
        extra+=(-DPACIFIC_MONADO_SENSORS=1)
        ;;
    *) echo 'PACIFIC_MONADO_SENSORS must be 0 or 1' >&2; exit 2 ;;
esac
"$bin/aarch64-linux-android34-clang++" -std=c++17 -O2 -Wall -Werror -fvisibility=hidden \
    -fno-exceptions -fno-rtti -static-libstdc++ -shared -fPIC -I"$d" layers.cpp ${extra[@]+"${extra[@]}"} \
    -landroid -lvulkan -llog -Wl,--no-undefined,-s,-soname,liblayers.so \
    -o "$d/lib/arm64-v8a/liblayers.so"
"$JAVA_HOME/bin/javac" --release 8 -cp "$ANDROID_JAR" -d "$d/classes" Probe.java
"$JAVA_HOME/bin/java" -cp "$BUILD_TOOLS/lib/d8.jar" com.android.tools.r8.D8 --min-api 34 \
    --lib "$ANDROID_JAR" --output "$d" "$d"/classes/org/gorevival/xr14/monado/*.class
"$BUILD_TOOLS/aapt2" link -I "$ANDROID_JAR" --manifest AndroidManifest.xml -o "$d/base.apk"
(cd "$d"; zip -q base.apk classes.dex lib/arm64-v8a/liblayers.so)
"$BUILD_TOOLS/zipalign" -p 4 "$d/base.apk" "$d/aligned.apk"
if [[ ! -f layers.keystore ]]; then
    "$JAVA_HOME/bin/keytool" -genkeypair -keystore layers.keystore -alias layers \
        -storepass android -keypass android -keyalg RSA -keysize 2048 -validity 3650 \
        -dname "CN=Local diagnostic"
fi
"$BUILD_TOOLS/apksigner" sign --ks layers.keystore --ks-pass pass:android \
    --out "$apk" "$d/aligned.apk"
"$BUILD_TOOLS/apksigner" verify "$apk"
