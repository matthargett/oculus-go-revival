#!/bin/bash
set -euo pipefail
cd "$(dirname "$0")"
: "${HYPERXR:?set to native/openxr-runtime from HyperXR f96071c}"
export PATH="$JAVA_HOME/bin:$PATH"
llvm=("$ANDROID_NDK_HOME"/toolchains/llvm/prebuilt/*/bin)
tools=("$ANDROID_NDK_HOME"/shader-tools/*)
glue=$ANDROID_NDK_HOME/sources/android/native_app_glue
loader=${LOADER_BUILD:-../loader/build}/lib/arm64-v8a/libopenxr_loader.so
bt=$BUILD_TOOLS
case ${1:-all} in
    all) variants="gles pixel" ;;
    gles|pixel) variants=$1 ;;
    *) echo "usage: $0 [gles|pixel|all]" >&2; exit 2 ;;
esac
mkdir -p build
python3 shaders.py "${SHADER_TOOLS:-$tools}"
"$llvm/aarch64-linux-android25-clang" -O2 -mcpu=kryo -fPIC -c "$glue/android_native_app_glue.c" -o build/glue.o
ks=build/debug.keystore
if [[ ! -f "$ks" ]];then
    keytool -genkeypair -keystore "$ks" -alias prism -storepass android -keypass android \
        -keyalg RSA -keysize 2048 -validity 3650 -dname "CN=Prism local debug"
fi
for variant in $variants; do
    dir=build/$variant
    abi=$dir/lib/arm64-v8a
    mkdir -p "$abi"
    cp "$loader" "$abi/"
    if [[ $variant == pixel ]]; then
        : "${MARLIN_LIBS:?set to the private Marlin arm64-v8a library directory}"
        for name in adreno_utils c++ cutils go_vk gsl llvm-glnext marlin marlinhw nativewindow sync; do
            cp "$MARLIN_LIBS/lib$name.so" "$abi/"
        done
        cp AndroidManifest.xml "$dir/"
        args=(-DPRISM_VK vulkan.cpp -lgo_vk)
    else
        sed -e 's/org.gorevival.prism"/org.gorevival.prism.gles"/' -e 's/label="Prism"/label="Prism GLES"/' \
            AndroidManifest.xml >"$dir/AndroidManifest.xml"
        args=(gles.cpp -lEGL -lGLESv3)
    fi
    "$llvm/aarch64-linux-android25-clang++" -std=c++17 -O3 -mcpu=kryo -fPIC -shared \
        -Wall -Wextra -Werror -Wno-missing-field-initializers -nostdlib++ -fno-exceptions -fno-rtti \
        -I"$glue" -I"$HYPERXR/include" prism.cpp build/glue.o -L"$abi" "${args[@]}" \
        -lopenxr_loader -landroid -llog -ldl -Wl,--no-undefined -o "$abi/libprism.so"
    "$bt/aapt2" link -I "$ANDROID_JAR" --manifest "$dir/AndroidManifest.xml" -o "$dir/base.apk"
    (cd "$dir"; zip -q base.apk lib/arm64-v8a/*.so)
    "$bt/zipalign" -f -p 4 "$dir/base.apk" "$dir/aligned.apk"
    out="build/prism-$variant.apk"
    "$bt/apksigner" sign --ks "$ks" --ks-pass pass:android --out "$out" "$dir/aligned.apk"
    "$bt/apksigner" verify "$out"
    echo "$out"
done
