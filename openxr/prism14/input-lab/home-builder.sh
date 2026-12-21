#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-only
# Run only inside a fresh scratch copy of the Prism Home sources.
set -euo pipefail
umask 077
cd "$(dirname "$0")"
: "${ANDROID_NDK_HOME:?}" "${REPO:?}" "${JAVA_HOME:?}"
export PATH="$JAVA_HOME/bin:$PATH"
toolchains=("$ANDROID_NDK_HOME"/toolchains/llvm/prebuilt/*/bin)
cc=${TOOL:-${toolchains[0]}}/aarch64-linux-android34-clang
out="$PWD/home-probe.apk"
stage=$(mktemp -d)
trap 'rm -rf "$stage"' EXIT
cp ../home/{Home.java,Menu.java,build.sh,AndroidManifest.xml} timing.c "$stage/"
python3 -B inject-home.py "$stage"
cd "$stage"
mkdir -p build/lib/arm64-v8a
"$cc" -std=c11 -fPIC -shared -O2 -Wall -Werror timing.c -landroid -llog -o build/lib/arm64-v8a/libtiming.so
bash build.sh
(cd build; zip -q base.apk lib/arm64-v8a/libtiming.so)
"$BUILD_TOOLS/zipalign" -f 4 build/base.apk build/with-probe.apk
ks=${CLIENT_KEY:-"$REPO/openxr/scene/build/debug.keystore"}
"$BUILD_TOOLS/apksigner" sign --ks "$ks" --ks-pass pass:android --out "$out" build/with-probe.apk
"$BUILD_TOOLS/apksigner" verify "$out"
