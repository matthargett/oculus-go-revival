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
if [[ ! -f pair.keystore ]]; then
    "$JAVA_HOME/bin/keytool" -genkeypair -keystore pair.keystore -alias pair \
        -storepass android -keypass android -keyalg RSA -keysize 2048 -validity 3650 \
        -dname "CN=Local diagnostic"
fi
package_probe() {
    local manifest=$1 apk=$2
    "$BUILD_TOOLS/aapt2" link -I "$ANDROID_JAR" --manifest "$manifest" -o "$d/$apk"
    (cd "$d"; zip -q "$apk" classes.dex lib/arm64-v8a/libpair.so)
    "$BUILD_TOOLS/zipalign" -f -p 4 "$d/$apk" "$d/aligned.apk"
    "$BUILD_TOOLS/apksigner" sign --ks pair.keystore --ks-pass pass:android \
        --out "$apk" "$d/aligned.apk"
    "$BUILD_TOOLS/apksigner" verify "$apk"
}
case ${1:-single} in
    single) package_probe AndroidManifest.xml ipc.apk ;;
    split) package_probe Service.xml ipc-service.apk
           package_probe Client.xml ipc-client.apk ;;
    *) echo "usage: bash build.sh [single|split]" >&2; exit 2 ;;
esac
