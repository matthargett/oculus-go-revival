#!/bin/bash
# SPDX-License-Identifier: MIT
set -eu
umask 077
cd "$(dirname "$0")"
d=$(mktemp -d)
trap 'rm -rf "$d"' EXIT
mkdir -p "$d/lib/arm64-v8a" "$d/classes"
tools=("$ANDROID_NDK_HOME"/toolchains/llvm/prebuilt/*/bin)
export PATH="$JAVA_HOME/bin:$BUILD_TOOLS:$PATH"
"${tools[0]}/aarch64-linux-android34-clang++" -std=c++17 -O2 -Wall -Werror -fvisibility=hidden \
  -fno-exceptions -fno-rtti -static-libstdc++ -shared -fPIC caps.cpp -landroid -lvulkan -llog \
  -Wl,--no-undefined,-s,-soname,libcaps.so -o "$d/lib/arm64-v8a/libcaps.so"
javac --release 11 -cp "$ANDROID_JAR" -d "$d/classes" Probe.java
java -cp "$BUILD_TOOLS/lib/d8.jar" com.android.tools.r8.D8 --min-api 34 --lib "$ANDROID_JAR" \
    --output "$d" "$d"/classes/org/gorevival/xr14/monadocaps/*.class
aapt2 link -I "$ANDROID_JAR" --manifest AndroidManifest.xml -o "$d/base.apk"
(cd "$d"; zip -q base.apk classes.dex lib/arm64-v8a/libcaps.so)
zipalign -p 4 "$d/base.apk" "$d/aligned.apk"
apksigner sign --ks "$1/guest.keystore" --ks-pass pass:android --out "$1/caps.apk" "$d/aligned.apk"
apksigner verify "$1/caps.apk"
