#!/bin/bash
set -euo pipefail
cd "$(dirname "$0")"
export PATH="$JAVA_HOME/bin:$PATH"
llvm=("$ANDROID_NDK_HOME"/toolchains/llvm/prebuilt/*/bin)
glue=$ANDROID_NDK_HOME/sources/android/native_app_glue
loader=${LOADER_BUILD:-../loader/build}
bt=$BUILD_TOOLS
abi=build/lib/arm64-v8a
variant=(-lEGL -lGLESv3)
name=layers
manifest=AndroidManifest.xml
case ${1:-gles} in
    gles) ;;
    vulkan)
        variant=(-DLAYERS_VK -lvulkan)
        name=layers-vk
        manifest=build/layers-vk.xml
        mkdir -p build
        sed 's/package="org.gorevival.layers"/package="org.gorevival.layers.vk"/' AndroidManifest.xml >"$manifest" ;;
    *) exit 2 ;;
esac
case ${2:-} in
    '') ;;
    array|curved|arcs|faces)
        variant+=(-DLAYERS_ARRAY)
        if [ "$2" != array ]; then variant+=(-DLAYERS_CURVED); fi
        if [ "$2" = curved ]; then variant+=(-DLAYERS_SKY); fi
        if [ "$2" = faces ]; then variant+=(-DLAYERS_SKY -DLAYERS_FACES); fi
        name=$name-$2
        mkdir -p build
        sed 's/package="org.gorevival.layers[^"]*/&.'"$2"'/' "$manifest" >build/array.xml
        manifest=build/array.xml ;;
    *) exit 2 ;;
esac
mkdir -p "$abi"
case ${LAYER_TEST_API:-25} in
    25) ;;
    34)
        sed 's/android:targetSdkVersion="25"/android:targetSdkVersion="34"/' "$manifest" >build/manifest34.xml
        manifest=build/manifest34.xml ;;
    *) exit 2 ;;
esac
cp "$loader/lib/arm64-v8a/libopenxr_loader.so" "$abi/"
"$llvm/aarch64-linux-android25-clang" -O2 -mcpu=kryo -fPIC -c "$glue/android_native_app_glue.c" -o build/glue.o
"$llvm/aarch64-linux-android25-clang++" -std=c++17 -O3 -mcpu=kryo -fPIC -shared \
    -Wall -Wextra -Werror -Wno-missing-field-initializers -nostdlib++ -fno-exceptions -fno-rtti \
    -I"$glue" -I"$HYPERXR/include" main.cpp build/glue.o -L"$abi" "${variant[@]}" \
    -lopenxr_loader -landroid -llog -ldl -Wl,--no-undefined -o "$abi/liblayers.so"
"$bt/aapt2" link -I "$ANDROID_JAR" --manifest "$manifest" -o build/base.apk
(cd build; zip -q base.apk lib/arm64-v8a/*.so)
"$bt/zipalign" -f -p 4 build/base.apk build/aligned.apk
"$bt/apksigner" sign --ks "$loader/debug.keystore" --ks-pass pass:android --out "build/$name.apk" build/aligned.apk
"$bt/apksigner" verify "build/$name.apk"
