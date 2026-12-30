#!/bin/bash
# SPDX-License-Identifier: GPL-3.0-only
# Scratch-only P3 build. No device commands.
set -euo pipefail
umask 077
if [[ $# -lt 1 || $# -gt 2 || $1 != /* || $# -eq 2 && ${2:-} != --source-only ]]; then
  echo 'usage: bash build.sh ABSOLUTE_OUTPUT_DIRECTORY [--source-only]' >&2
  exit 2
fi
out=$1
here=$(cd "$(dirname "$0")" && pwd)
scene=$(cd "$here/../.." && pwd)
mkdir -p "$out"
work=$(mktemp -d "$out/p3-build.XXXXXXXX")
trap 'rm -rf "$work"' EXIT
mkdir "$work"/{clients,dawn-vk}
cp "$scene"/{prism.cpp,prism.h,quality.h,vulkan.cpp} "$scene"/ipc/{capture.h,settings.h} \
   "$scene"/dawn/{prism.wgsl,start.h} "$work/clients/"
cp "$scene"/../prism14/dawn-vk/{renderer.cpp,*.h} "$work/dawn-vk/"
sed -e 's/package="org.gorevival.prism"/package="org.gorevival.prism.p3"/' \
    -e 's/Version="25"/Version="34"/g' -e '/android:glEsVersion/d' \
    -e '/com.samsung.android.vr.application.mode/d' "$scene/AndroidManifest.xml" >"$work/clients/AndroidManifest.xml"
cd "$work/clients"
patch -f -F 0 -p1 <"$scene/ipc/guest.patch"
cd ..
patch -f -F 0 -p1 <"$here/p3.diff"
printf '#define PRISM_DAWN_ENCODE 0\n' >clients/dawn-encode-mode.h
{
  printf 'constexpr const char prismShader[]=R"wgsl('
  cat clients/prism.wgsl
  printf ')wgsl";\n'
} >clients/shader.h
shasum -a 256 -c "$here/staged.sha256"
# Optional effect ladder, PRISM_RUNG=0..5, applied after the staged sources are verified.
rung=${PRISM_RUNG:-}
if [[ -n $rung ]]; then
  python3 -B "$scene/ladder/ladder.py" "$rung" clients/prism.wgsl clients/prism.cpp
  {
    printf 'constexpr const char prismShader[]=R"wgsl('
    cat clients/prism.wgsl
    printf ')wgsl";\n'
  } >clients/shader.h
fi
apk=$out/p3${rung:+-r$rung}.apk
# P3_STAGE=DIR keeps the staged, verified sources for a build elsewhere (see ../../js).
if [[ -n ${P3_STAGE:-} ]]; then cp -R clients dawn-vk "$P3_STAGE/"; fi
if [[ ${2:-} == --source-only ]]; then exit 0; fi
: "${ANDROID_NDK_HOME:?NDK r30}" "${ANDROID_JAR:?API 34 android.jar}" "${BUILD_TOOLS:?SDK build-tools directory}"
: "${JAVA_HOME:?JDK}" "${OPENXR_INCLUDE:?OpenXR include directory}" "${KHR_LOADER:?arm64 libopenxr_loader.so}"
: "${P3_KEYSTORE:?local test signing keystore}"
export PATH="$JAVA_HOME/bin:$BUILD_TOOLS:$PATH"
kit=${DAWN_BUILD:-"$scene/build/dawn"}
llvm=("$ANDROID_NDK_HOME"/toolchains/llvm/prebuilt/*/bin)
cc=${llvm[0]}/aarch64-linux-android34-clang
glue=$ANDROID_NDK_HOME/sources/android/native_app_glue
if [[ -e "$apk" || -L "$apk" ]]; then
  echo 'Use a fresh output directory' >&2
  exit 2
fi
cd clients
abi=lib/arm64-v8a
mkdir -p "$abi" assets/licenses
cp "$KHR_LOADER" "$abi/libopenxr_loader.so"
cp "$kit/dawn-license.txt" assets/licenses/
printf '49a3cb45735a23e596711ba3127e407cd34a0ce2ed09dbd4f1d1839006b96d0f  %s\n' "$abi/libopenxr_loader.so" | shasum -a 256 -c -
printf '6d77c0032dfbd5f5af35e0dabcf31658ab84f7ceeeb68e54b1f0faa92df250e4  %s\n' "$kit/arm64-v8a/libwebgpu_dawn.a" | shasum -a 256 -c -
printf '1c43dfd13b306e5bac47839ea90cd1882249a75c92963ade400d4c1165e42228  %s\n' assets/licenses/dawn-license.txt | shasum -a 256 -c -
"$cc" -O2 -mcpu=kryo -fPIC -c "$glue/android_native_app_glue.c" -o glue.o
"${cc}++" -O3 -mcpu=kryo -fPIC -shared -DPRISM_VK -fno-exceptions -fno-rtti \
  -Wall -Wextra -Werror -Wno-missing-field-initializers -Wno-unused-parameter -I. -I"$glue" -I"$OPENXR_INCLUDE" \
  -std=c++20 -static-libstdc++ -ffunction-sections -fdata-sections -Wl,--gc-sections,--exclude-libs,ALL \
  -isystem "$kit/dawn-headers/include" -DPRISM_DAWN_VULKAN_ONLY -DPRISM_DAWN_VERIFY -Wl,--wrap=dlsym \
  prism.cpp glue.o -L"$abi" ../dawn-vk/renderer.cpp "$kit/arm64-v8a/libwebgpu_dawn.a" -lz \
  -lvulkan -lopenxr_loader -landroid -llog -ldl -lm -Wl,--no-undefined,-s,-soname,libprism.so -o "$abi/libprism.so"
aapt2 link -I "$ANDROID_JAR" --manifest AndroidManifest.xml -o base.apk
zip -q base.apk "$abi/libopenxr_loader.so" "$abi/libprism.so" assets/licenses/dawn-license.txt
zipalign -f -p 4 base.apk aligned.apk
apksigner sign --ks "$P3_KEYSTORE" --out "$apk" aligned.apk
apksigner verify "$apk"
shasum -a 256 "$abi/libprism.so" "$apk"
