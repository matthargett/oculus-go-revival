#!/bin/bash
# SPDX-License-Identifier: Apache-2.0
set -euo pipefail
cd "$(dirname "$0")"
umask 077
: "${ANDROID_NDK_HOME:?}" "${JAVA_HOME:?}" "${BUILD_TOOLS:?}" "${ANDROID_JAR:?}"
tools=("$ANDROID_NDK_HOME"/toolchains/llvm/prebuilt/*/bin)
bin=${tools[0]}
d=$(mktemp -d "$PWD/.pair.XXXXXX")
trap 'rm -rf "$d"' EXIT
mkdir -p "$d/lib/arm64-v8a" "$d/classes"
"$SHADER_TOOLS/glslc" -O --target-env=vulkan1.1 verify.comp -o "$d/verify.spv"
"$SHADER_TOOLS/spirv-val" --target-env vulkan1.1 "$d/verify.spv"
python3 - "$d/verify.spv" >"$d/verify.h" <<'PYGEN'
import struct,sys
vals=struct.iter_unpack('<I',open(sys.argv[1],'rb').read())
print('static const uint32_t shader[]={'+','.join(hex(v) for v, in vals)+'};')
PYGEN
"$bin/aarch64-linux-android34-clang++" -std=c++17 -O2 -Wall -Werror -fvisibility=hidden \
    -fno-rtti -mcpu=kryo -static-libstdc++ -shared -fPIC -I"$d" pair.cpp \
    -landroid -lvulkan -llog -Wl,--no-undefined,-s,-soname,libpair.so \
    -o "$d/lib/arm64-v8a/libpair.so"
"$JAVA_HOME/bin/javac" --release 8 -cp "$ANDROID_JAR" -d "$d/classes" Probe.java Receiver.java
"$JAVA_HOME/bin/java" -cp "$BUILD_TOOLS/lib/d8.jar" com.android.tools.r8.D8 --min-api 34 \
    --lib "$ANDROID_JAR" --output "$d" "$d"/classes/org/gorevival/xr14/ipc/*.class
"$BUILD_TOOLS/aapt2" link -I "$ANDROID_JAR" --manifest AndroidManifest.xml -o "$d/base.apk"
(cd "$d"; zip -q base.apk classes.dex lib/arm64-v8a/libpair.so)
"$BUILD_TOOLS/zipalign" -p 4 "$d/base.apk" "$d/aligned.apk"
if [[ ! -f pair.keystore ]]; then
    "$JAVA_HOME/bin/keytool" -genkeypair -keystore pair.keystore -alias pair \
        -storepass android -keypass android -keyalg RSA -keysize 2048 -validity 3650 \
        -dname "CN=Local diagnostic"
fi
"$BUILD_TOOLS/apksigner" sign --ks pair.keystore --ks-pass pass:android \
    --out ipc.apk "$d/aligned.apk"
"$BUILD_TOOLS/apksigner" verify ipc.apk
