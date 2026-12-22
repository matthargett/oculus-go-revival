#!/bin/bash
# SPDX-License-Identifier: Apache-2.0
set -euo pipefail
cd "$(dirname "$0")"
umask 077
: "${ANDROID_NDK_HOME:?}" "${JAVA_HOME:?}" "${BUILD_TOOLS:?}" "${ANDROID_JAR:?}"
tools=("$ANDROID_NDK_HOME"/toolchains/llvm/prebuilt/*/bin)
bin=${tools[0]}
d=$(mktemp -d "$PWD/.inventory.XXXXXX")
trap 'rm -rf "$d"' EXIT
mkdir -p "$d/lib/arm64-v8a" "$d/classes"
"$bin/aarch64-linux-android34-clang++" -std=c++17 -O2 -Wall -Werror -fvisibility=hidden \
    -fno-exceptions -fno-rtti -static-libstdc++ -shared -fPIC -I"$d" shared.cpp \
    -lEGL -lGLESv3 -landroid -lvulkan -llog -Wl,--no-undefined,-s,-soname,libshared.so \
    -o "$d/lib/arm64-v8a/libshared.so"
"$JAVA_HOME/bin/javac" --release 8 -cp "$ANDROID_JAR" -d "$d/classes" Probe.java
"$JAVA_HOME/bin/java" -cp "$BUILD_TOOLS/lib/d8.jar" com.android.tools.r8.D8 --min-api 34 \
    --lib "$ANDROID_JAR" --output "$d" "$d"/classes/org/gorevival/xr14/shared/*.class
"$BUILD_TOOLS/aapt2" link -I "$ANDROID_JAR" --manifest AndroidManifest.xml -o "$d/base.apk"
(cd "$d"; zip -q base.apk classes.dex lib/arm64-v8a/libshared.so)
"$BUILD_TOOLS/zipalign" -p 4 "$d/base.apk" "$d/aligned.apk"
if [[ ! -f shared.keystore ]]; then
    "$JAVA_HOME/bin/keytool" -genkeypair -keystore shared.keystore -alias shared \
        -storepass android -keypass android -keyalg RSA -keysize 2048 -validity 3650 \
        -dname "CN=Local diagnostic"
fi
"$BUILD_TOOLS/apksigner" sign --ks shared.keystore --ks-pass pass:android \
    --out shared.apk "$d/aligned.apk"
"$BUILD_TOOLS/apksigner" verify shared.apk
