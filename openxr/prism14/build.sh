#!/bin/bash
set -euo pipefail
cd "$(dirname "$0")"
umask 077
source ./common.sh
mkdir -p build/classes build/lib/arm64-v8a
export USE_VK=${USE_VK:-1}
python3 -B prepare.py
files=(adapter.cpp display.cpp)
if [[ $USE_VK = 1 ]]; then files+=(-DGFX_VK wsi.cpp -lvulkan); fi
lib=build/lib/arm64-v8a/libpacificxr.so
"$TOOL/aarch64-linux-android34-clang++" -std=c++17 -O2 -mcpu=kryo -fPIC -shared -nostdlib++ -fno-exceptions -fno-rtti \
  -fvisibility=hidden -I. -I"$HYPERXR/src" -I"$HYPERXR/include" \
  "${files[@]}" -lEGL -lGLESv3 -llog -landroid -ldl -Wl,--no-undefined,-s,-soname,libpacificxr.so,--version-script,exports.map -o "$lib"
"$TOOL/llvm-readelf" --dyn-syms "$lib" |grep xrNegotiate
javac --release 8 -cp "$ANDROID_JAR" -d build/classes RuntimeService.java
"$JAVA_HOME/bin/java" -cp "$BUILD_TOOLS/lib/d8.jar" com.android.tools.r8.D8 --min-api 34 --lib "$ANDROID_JAR" --output build build/classes/org/gorevival/openxr/RuntimeService.class
"$BUILD_TOOLS/aapt2" link -I "$ANDROID_JAR" --manifest AndroidManifest.xml -o build/base.apk
(cd build; zip -q base.apk classes.dex lib/arm64-v8a/libpacificxr.so)
"$BUILD_TOOLS/zipalign" -f -p 4 build/base.apk build/aligned.apk
out=pacificxr14-check-gl.apk
if [[ $USE_VK = 1 ]]; then out=pacificxr14-check.apk; fi
ks=${RUNTIME_KEY:-"$REPO/openxr/runtime/build/debug.keystore"}
local_key
"$BUILD_TOOLS/apksigner" sign --ks "$ks" --ks-pass pass:android --out "$out" build/aligned.apk
"$BUILD_TOOLS/apksigner" verify "$out"
