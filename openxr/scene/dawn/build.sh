#!/bin/bash
set -euo pipefail
cd "$(dirname "$0")"
src=$PWD
scene=${SCENE_SRC:-$(cd .. && pwd)}
bt=$BUILD_TOOLS
export PATH="$JAVA_HOME/bin:$PATH"
bin=("$ANDROID_NDK_HOME"/toolchains/llvm/prebuilt/*/bin)
cc=${bin[0]}/aarch64-linux-android25-clang
cxx=$cc++
glue=$ANDROID_NDK_HOME/sources/android/native_app_glue
case ${1:-demo} in
    all) variants="demo checks" ;;
    demo|checks) variants=${1:-demo} ;;
    *) echo "usage: $0 [demo|checks|all]" >&2; exit 2 ;;
esac
out=${DAWN_BUILD:-$src/build}
mkdir -p "$out"
cd "$out"
python3 "$src/fetch.py" $variants
ks=${DEBUG_KEYSTORE:-debug.keystore}
if [[ ! -f $ks ]]; then
    keytool -genkeypair -keystore "$ks" -alias prism -storepass android -keypass android \
        -keyalg RSA -keysize 2048 -validity 3650 -dname "CN=Prism Dawn local debug"
fi
flags=(-std=c++20 -O2 -mcpu=kryo -fPIC -shared -static-libstdc++ -fno-rtti \
       -I"$src" -I. -Idawn-headers/include -ffunction-sections -fdata-sections \
       -Wl,--gc-sections,--no-undefined,--exclude-libs,ALL -Wl,-s)
links=(arm64-v8a/libwebgpu_dawn.a -llog -landroid -lEGL -lGLESv3 -ldl -lz)
for mode in $variants; do
    abi=$mode/lib/arm64-v8a
    mkdir -p "$abi" "$mode/assets/licenses"
    cp dawn-license.txt "$mode/assets/licenses/"
    files=(assets/licenses/dawn-license.txt)
    if [[ $mode == demo ]]; then
        : "${HYPERXR:?Set HYPERXR to native/openxr-runtime from HyperXR}"
        cp "${LOADER_BUILD:-$scene/../loader/build}"/lib/arm64-v8a/libopenxr_loader.so "$abi/"
        sed -e 's/org.gorevival.prism"/org.gorevival.prism.dawn"/' \
            -e 's/label="Prism"/label="Prism Dawn"/' "$scene/AndroidManifest.xml" >"$mode/AndroidManifest.xml"
        python3 -c 'import sys; print("constexpr const char prismShader[] = R\"wgsl(" + open(sys.argv[1]).read() + ")wgsl\";")' \
            "$src/prism.wgsl" > shader.h
        "$cc" -O2 -mcpu=kryo -fPIC -c "$glue/android_native_app_glue.c" -o glue.o
        "$cxx" "${flags[@]}" -fno-exceptions -I"$scene" -I"$glue" -I"$HYPERXR/include" \
            "$scene/prism.cpp" "$src/renderer.cpp" glue.o -L"$abi" -lopenxr_loader \
            "${links[@]}" -o "$abi/libprism.so"
        files+=(lib/arm64-v8a/libprism.so lib/arm64-v8a/libopenxr_loader.so)
        name=prism-dawn
    else
        cp "$src"/checks/{AndroidManifest.xml,Main.java} "$mode/"
        cp "$src"/checks/{bundle.cjs,cts-entry.js,gpu-fixture.js} .
        mkdir -p node qobj "$mode/classes"
        cp "$src"/checks/node/package*.json node/
        cp quickjs/LICENSE "$mode/assets/licenses/quickjs.txt"
        cp webgpu/LICENSE.txt "$mode/assets/licenses/gpuweb-cts.txt"
        npm ci --prefix node --no-audit --no-fund --ignore-scripts
        node bundle.cjs
        python3 "$src/checks/select_tests.py"
        python3 -c 'print("constexpr const char ctsSource[] = R\"GPUWeb(" + open("quick-cts.js").read() + ")GPUWeb\";")' > quick-cts.h
        objects=()
        for f in quickjs libregexp libunicode cutils dtoa; do
            "$cc" -c -mcpu=kryo -O2 -fPIC -D_GNU_SOURCE '-DCONFIG_VERSION="2025-09-13"' \
                 quickjs/$f.c -o "qobj/$f.o"
            objects+=("qobj/$f.o")
        done
        "$cxx" "${flags[@]}" -fexceptions -iquote quickjs -Wl,--wrap=dlopen \
            "$src/checks/proof.cpp" "${objects[@]}" "${links[@]}" -o "$abi/libproof.so"
        javac --release 8 -cp "$ANDROID_JAR" -d "$mode/classes" "$mode/Main.java"
        "$bt/d8" --min-api 25 --lib "$ANDROID_JAR" --output "$mode" \
            "$mode/classes"/org/gorevival/dawnproof/*.class
        files+=(classes.dex lib/arm64-v8a/libproof.so assets/licenses/quickjs.txt assets/licenses/gpuweb-cts.txt)
        name=dawn-checks
        if [[ -n ${MARLIN_LIBS:-} ]]; then
            # Private test only. Never copy staged vendor libraries to the repository.
            for so in adreno_utils c++ cutils go_vk gsl llvm-glnext marlin marlinhw nativewindow sync; do
                cp "$MARLIN_LIBS/lib$so.so" "$abi/"
                files+=("lib/arm64-v8a/lib$so.so")
            done
            name=dawn-checks-private
        fi
    fi
    "$bt/aapt2" link -I "$ANDROID_JAR" --manifest "$mode/AndroidManifest.xml" -o "$mode/base.apk"
    (cd "$mode"; zip -q base.apk "${files[@]}")
    "$bt/zipalign" -f -p 4 "$mode/base.apk" "$mode/aligned.apk"
    "$bt/apksigner" sign --ks "$ks" --ks-pass pass:android --out "$name.apk" "$mode/aligned.apk"
    "$bt/apksigner" verify "$name.apk"
    echo "$PWD/$name.apk"
done
