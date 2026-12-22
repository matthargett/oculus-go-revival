#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-2.0-only
set -euo pipefail
cd "$(dirname "$0")"
out=$1
jar=${ANDROID_JAR:?}
tools=${BUILD_TOOLS:?}
tmp=$(mktemp -d "$out/tmp.XXXXXX")
trap 'rm -rf "$tmp"' EXIT
mkdir -p "$tmp/classes" "$tmp/lib/arm64-v8a"
"$TOOL/aarch64-linux-android25-clang++" -std=c++17 -shared -fPIC -mcpu=kryo -O3 -static-libstdc++ -fvisibility=hidden -Wl,-s -Wl,--no-undefined -Wl,-Bsymbolic -Wl,--exclude-libs,ALL -idirafter "$FFSRC" -idirafter "$FFBUILD" original.cpp "$FFBUILD/libavformat/libavformat.a" "$FFBUILD/libavcodec/aom_film_grain.o" "$FFBUILD/libavcodec/libavcodec.a" "$FFBUILD/libavutil/libavutil.a" -landroid -lGLESv3 -lEGL -lm -o "$tmp/lib/arm64-v8a/liboriginal.so"
javac --release 8 -cp "$jar" -d "$tmp/classes" Main.java
"$tools/d8" --min-api 29 --lib "$jar" --output "$tmp" "$tmp"/classes/org/gorevival/originalcpu/*.class
"$tools/aapt2" link -o "$tmp/base.apk" -I "$jar" --manifest AndroidManifest.xml
(cd "$tmp";zip -q base.apk classes.dex lib/arm64-v8a/liboriginal.so)
"$tools/zipalign" -f 4 "$tmp/base.apk" "$tmp/aligned.apk"
key=$out/debug.keystore
if [[ ! -e "$key" ]]; then
  keytool -genkeypair -keystore "$key" -storepass android -keypass android -alias debug \
    -keyalg RSA -keysize 2048 -validity 3650 -dname 'CN=Pacific CPU test'
fi
"$tools/apksigner" sign --ks "$key" --ks-pass pass:android --out "$tmp/signed.apk" "$tmp/aligned.apk"
"$tools/apksigner" verify "$tmp/signed.apk"
mv "$tmp/signed.apk" "$out/OriginalCPU.apk"
