#!/bin/bash
# SPDX-License-Identifier: Apache-2.0
# Package the signed Android 14 r10 CTS runner's original arm64 library.
set -euo pipefail
cd "$(dirname "$0")"
apk=$1
d=$2
[[ $d = /* && ! -e $d/base.apk && ! -e $d/lib ]] || exit 2
export PATH="$JAVA_HOME/bin:$BUILD_TOOLS:$PATH"
echo "3ee3c2392540e47af3de8af328ec07ee00c6013fe954bd538ec98c34f5577c81  $apk" | shasum -a256 -c -
apksigner verify "$apk"
mkdir -p "$d/lib/arm64-v8a"
unzip -p "$apk" lib/arm64-v8a/libdeqp.so >"$d/lib/arm64-v8a/libdeqp.so"
aapt2 link -I "$ANDROID_JAR" --manifest AndroidManifest.xml -o "$d/base.apk"
(cd "$d";zip -q -1 base.apk lib/arm64-v8a/libdeqp.so)
zipalign -fp 4 "$d/base.apk" "$d/aligned.apk"
apksigner sign --ks "$d/guest.keystore" --ks-pass pass:android --out "$d/deqp14.apk" "$d/aligned.apk"
apksigner verify "$d/deqp14.apk"
