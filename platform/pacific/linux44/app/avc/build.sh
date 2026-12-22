#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-2.0-only
set -euo pipefail
cd "$(dirname "$0")"
out=$1
jar=${ANDROID_JAR:?}
tools=${BUILD_TOOLS:?}
tmp=$(mktemp -d "$out/tmp.XXXXXX")
trap 'rm -rf "$tmp"' EXIT
mkdir "$tmp/classes"
javac --release 8 -cp "$jar" -d "$tmp/classes" Main.java VideoSink.java
"$tools/d8" --min-api 29 --lib "$jar" --output "$tmp" "$tmp"/classes/org/gorevival/originalmedia/*.class
"$tools/aapt2" link -0 mp4 -0 webm -o "$tmp/base.apk" -I "$jar" --manifest AndroidManifest.xml -A "$out/assets"
zip -q -j "$tmp/base.apk" "$tmp/classes.dex"
"$tools/zipalign" -f 4 "$tmp/base.apk" "$tmp/aligned.apk"
key=$out/debug.keystore
if [[ ! -e "$key" ]]; then
  keytool -genkeypair -keystore "$key" -storepass android -keypass android -alias debug \
    -keyalg RSA -keysize 2048 -validity 3650 -dname 'CN=Pacific decoder test'
fi
"$tools/apksigner" sign --ks "$key" --ks-pass pass:android --out "$tmp/signed.apk" "$tmp/aligned.apk"
"$tools/apksigner" verify "$tmp/signed.apk"
mv "$tmp/signed.apk" "$out/OriginalMedia.apk"
