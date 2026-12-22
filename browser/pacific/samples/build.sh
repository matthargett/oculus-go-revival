#!/usr/bin/env bash
# SPDX-License-Identifier: BSD-3-Clause
set -euo pipefail
cd "$(dirname "$0")"
jar=${ANDROID_JAR:-${ANDROID_HOME:-}/platforms/android-34/android.jar}
tools=${BUILD_TOOLS:-${ANDROID_HOME:-}/build-tools/34.0.0}
python3 -B stage.py --verify --deps-only
mkdir -p build
temp=$(mktemp -d build/temp.XXXXXX)
trap 'rm -rf "$temp"' EXIT
mkdir "$temp/classes" "$temp/assets"
cp ../index.html "$temp/assets/probe.html"
cp -R build/deps "$temp/assets/"
if [[ "${PACIFIC_VP9:-0}" == 1 ]]; then
  cp build/media/{small-avc.mp4,small-vp9.mp4,everest-vp9.webm} "$temp/assets/deps/"
fi
javac --release 8 -cp "$jar" -d "$temp/classes" Main.java SampleServer.java NativeAudio.java
"$tools/d8" --min-api 29 --lib "$jar" --output "$temp" "$temp"/classes/org/gorevival/websamples/*.class
"$tools/aapt2" link -0 mp4 -0 webm -o "$temp/base.apk" -I "$jar" --manifest AndroidManifest.xml -A "$temp/assets"
zip -q -j "$temp/base.apk" "$temp/classes.dex"
if [[ "${PACIFIC_ORIGINAL_MEDIA:-0}" == 1 ]]; then
  mkdir -p "$temp/lib/arm64-v8a"
  bash build-original.sh "$temp/lib/arm64-v8a/liboriginalstream.so"
  (cd "$temp"; zip -q base.apk lib/arm64-v8a/liboriginalstream.so)
fi
"$tools/zipalign" -f 4 "$temp/base.apk" "$temp/aligned.apk"
key=build/debug.keystore
if [[ ! -e "$key" ]]; then
  keytool -genkeypair -keystore "$key" -storepass android -keypass android -alias debug \
    -keyalg RSA -keysize 2048 -validity 3650 -dname 'CN=Pacific Web Samples'
fi
"$tools/apksigner" sign --ks "$key" --ks-pass pass:android --out "$temp/signed.apk" "$temp/aligned.apk"
"$tools/apksigner" verify "$temp/signed.apk"
mv "$temp/signed.apk" build/WebSamples.apk
