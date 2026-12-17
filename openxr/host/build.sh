#!/bin/bash
set -euo pipefail
cd "$(dirname "$0")"
: "${M119_SRC:?Path to the patched M119 source tree}"
: "${HYPERXR:?Set HYPERXR as for the direct demo}"
flags=(-DPACIFIC_JAVA_HOST -DPACIFIC_TEST_PACKED)
case ${1:-gles} in
    gles) dir=. ; bundle=(--manifest AndroidManifest.xml) ; name=hostcheck ;;
    webgl) dir=webgl
        flags+=(-DPACIFIC_WEBGL)
        bundle=(--manifest webgl/AndroidManifest.xml -A webgl/assets)
        name=webglcheck ;;
    *) echo "Use gles or webgl" >&2; exit 2 ;;
esac
mkdir -p build/lib/arm64-v8a
classes=$(mktemp -d "$PWD/build/classes.XXXXXXXX")
trap 'rm -r "$classes"' EXIT
cp "${HOST_LOADER:-../loader/build/lib/arm64-v8a/libopenxr_loader.so}" build/lib/arm64-v8a/libopenxr_loader.so
activity="$M119_SRC/components/webxr/android/java/src/org/chromium/components/webxr/XrHostActivity.java"
grep -q 'Surface goXrSurface(' "$activity"
javac --release 8 -classpath "$ANDROID_JAR" -d "$classes" FramePipe.java XrSessionCoordinator.java "$dir/GpuProducer.java" "$activity" \
    "$M119_SRC/build/android/java/src/org/chromium/build/annotations/UsedByReflection.java"
bt=$BUILD_TOOLS
"$bt/d8" --min-api 25 --lib "$ANDROID_JAR" --output build \
    "$classes"/org/chromium/{components/webxr,build/annotations}/*.class
bin=("$ANDROID_NDK_HOME"/toolchains/llvm/prebuilt/*/bin)
"${bin[0]}/aarch64-linux-android25-clang++" -std=c++17 -O2 -mcpu=kryo -fPIC -shared -nostdlib++ \
    -fno-exceptions -fno-rtti "${flags[@]}" \
    -I"$ANDROID_NDK_HOME/sources/android/native_app_glue" -I"$VRAPI_HOME/Include" -I"$HYPERXR/include" \
    ../test.cpp -Lbuild/lib/arm64-v8a -lopenxr_loader -lEGL -lGLESv3 -llog -landroid \
    -Wl,--no-undefined -o build/lib/arm64-v8a/libhostcheck.so
"$bt/aapt2" link -I "$ANDROID_JAR" "${bundle[@]}" -o build/base.apk
(cd build; zip -q base.apk classes.dex lib/arm64-v8a/*.so)
"$bt/zipalign" -f -p 4 build/base.apk build/aligned.apk
"$bt/apksigner" sign --ks ../loader/build/debug.keystore --ks-pass pass:android \
    --out "build/$name.apk" build/aligned.apk
"$bt/apksigner" verify "build/$name.apk"
