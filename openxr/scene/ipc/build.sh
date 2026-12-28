#!/bin/bash
# SPDX-License-Identifier: GPL-3.0-only
set -euo pipefail
umask 077
cd "$(dirname "$0")"
[[ $1 = /* && -s "$1/guest.keystore" ]] || exit 2
out=$1
export PATH="$JAVA_HOME/bin:$BUILD_TOOLS:$PATH"
tools=("$ANDROID_NDK_HOME"/toolchains/llvm/prebuilt/*/bin)
tool=${tools[0]}/aarch64-linux-android34-clang
glue=$ANDROID_NDK_HOME/sources/android/native_app_glue
printf '49a3cb45735a23e596711ba3127e407cd34a0ce2ed09dbd4f1d1839006b96d0f  %s\n' "$KHR_LOADER" | shasum -a 256 -c -
# This adapter is for the same pinned inputs as the Prism 14 clients.
(
    cd ../../..
    awk '$2 ~ /^openxr\/scene\/(AndroidManifest.xml|prism.cpp|quality.h|prism.h|vulkan.cpp|shaders.py|scene.glsl|bounce.glsl|resolve.glsl)$/ {print; n++} END {if (n!=9) exit 2}' \
        openxr/prism14/inputs.sha256 | shasum -a 256 -c -
)
d=$(mktemp -d)
trap 'rm -rf "$d"' EXIT
cp ../{prism.cpp,prism.h,quality.h,shaders.py,vulkan.cpp,*.glsl} ../ladder/ladder.py capture.h settings.h split.py guest.patch "$d/"
sed -e 's/package="org.gorevival.prism"/package="org.gorevival.prism.ipc"/' \
    -e 's/Version="25"/Version="34"/g' -e '/android:glEsVersion/d' \
    -e '/com.samsung.android.vr.application.mode/d' ../AndroidManifest.xml >"$d/AndroidManifest.xml"
cd "$d"
patch -f -p1 -F 0 <guest.patch
# Optional effect ladder, PRISM_RUNG=0..5. Unset builds the pinned scene. See ../ladder/README.md.
rung=${PRISM_RUNG:-}
if [[ -n $rung ]]; then python3 -B ladder.py "$rung" scene.glsl bounce.glsl prism.cpp; fi
# Optional split of the shading passes, PRISM_SPLIT=1. Unset builds the pinned scene. See split.py.
split=${PRISM_SPLIT:+-split}
if [[ -n $split ]]; then python3 -B split.py settings.h vulkan.cpp; fi
abi=lib/arm64-v8a
mkdir -p "$abi" build
cp "$KHR_LOADER" "$abi/libopenxr_loader.so"
python3 -B shaders.py "$SHADER_TOOLS"
"$tool" -O2 -mcpu=kryo -fPIC -c "$glue/android_native_app_glue.c" -o glue.o
"${tool}++" -std=c++17 -O3 -mcpu=kryo -fPIC -shared -DPRISM_VK \
    -Wall -Wextra -Werror -Wno-missing-field-initializers -nostdlib++ -fno-exceptions -fno-rtti \
    -I"$glue" -I"$OPENXR_INCLUDE" prism.cpp vulkan.cpp glue.o -L"$abi" \
    -lvulkan -lopenxr_loader -landroid -llog -ldl -lm -Wl,--no-undefined,-s,-soname,libprism.so -o "$abi/libprism.so"
aapt2 link -I "$ANDROID_JAR" --manifest AndroidManifest.xml -o base.apk
zip -q base.apk lib/arm64-v8a/*.so
zipalign -f -p 4 base.apk aligned.apk
apksigner sign --ks "$out/guest.keystore" --ks-pass pass:android --out "$out/native${rung:+-r$rung}$split.apk" aligned.apk
apksigner verify "$out/native${rung:+-r$rung}$split.apk"
