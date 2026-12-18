#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-only
# Repackage only the local trusted build for a fresh, isolated Go RAM boot.
set -euo pipefail
umask 077
cd "$(dirname "$0")"
original=pacificxr14-check.apk
manifest=AndroidManifest.xml
if [[ ${USE_IMU:-0} == 1 ]]; then original=pacificxr14-imu.apk; manifest=build/AndroidManifest.xml; fi
out=${original%.apk}-default.apk
ks=${RUNTIME_KEY:-"$REPO/openxr/runtime/build/debug.keystore"}
if [[ ! -f "$ks" ]];then ks="$PWD/prism14-local.keystore";fi
[[ -f "$ks" ]]
export PATH="$JAVA_HOME/bin:$BUILD_TOOLS:$PATH"
apksigner verify "$original"
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
so=lib/arm64-v8a/libpacificxr.so
unzip -q "$original" "$so" -d "$tmp"
cmp "build/$so" "$tmp/$so"
sed '/<\/application>/i\
        <provider android:name=".DefaultRuntime" android:exported="true" android:authorities="org.khronos.openxr.system_runtime_broker"/>
' "$manifest" > "$tmp/AndroidManifest.xml"
javac --release 8 -cp "$ANDROID_JAR" -d "$tmp" RuntimeService.java DefaultRuntime.java
java -cp "$BUILD_TOOLS/lib/d8.jar" com.android.tools.r8.D8 --min-api 34 --lib "$ANDROID_JAR" \
    --output "$tmp" "$tmp"/org/gorevival/openxr/*.class
aapt2 link -I "$ANDROID_JAR" --manifest "$tmp/AndroidManifest.xml" --version-code 17 \
    --replace-version -o "$tmp/base.apk"
(cd "$tmp";zip -q base.apk classes.dex "$so")
zipalign -f -p 4 "$tmp/base.apk" "$tmp/aligned.apk"
apksigner sign --ks "$ks" --ks-pass pass:android --out "$out" "$tmp/aligned.apk"
apksigner verify "$out"
unzip -p "$out" "$so" |cmp "build/$so" -
echo "$out"
