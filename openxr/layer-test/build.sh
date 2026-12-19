#!/bin/bash
set -euo pipefail
cd "$(dirname "$0")"
export PATH="$JAVA_HOME/bin:$PATH"
llvm=("$ANDROID_NDK_HOME"/toolchains/llvm/prebuilt/*/bin)
glue=$ANDROID_NDK_HOME/sources/android/native_app_glue
loader=${LOADER_BUILD:-../loader/build}
bt=$BUILD_TOOLS
abi=build/lib/arm64-v8a
mkdir -p "$abi"
cp "$loader/lib/arm64-v8a/libopenxr_loader.so" "$abi/"
"$llvm/aarch64-linux-android25-clang" -O2 -mcpu=kryo -fPIC -c "$glue/android_native_app_glue.c" -o build/glue.o
"$llvm/aarch64-linux-android25-clang++" -std=c++17 -O3 -mcpu=kryo -fPIC -shared \
    -Wall -Wextra -Werror -Wno-missing-field-initializers -nostdlib++ -fno-exceptions -fno-rtti \
    -I"$glue" -I"$HYPERXR/include" main.cpp build/glue.o -L"$abi" -lEGL -lGLESv3 \
    -lopenxr_loader -landroid -llog -ldl -Wl,--no-undefined -o "$abi/liblayers.so"
"$bt/aapt2" link -I "$ANDROID_JAR" --manifest AndroidManifest.xml -o build/base.apk
(cd build; zip -q base.apk lib/arm64-v8a/*.so)
"$bt/zipalign" -f -p 4 build/base.apk build/aligned.apk
"$bt/apksigner" sign --ks "$loader/debug.keystore" --ks-pass pass:android --out build/layers.apk build/aligned.apk
"$bt/apksigner" verify build/layers.apk
