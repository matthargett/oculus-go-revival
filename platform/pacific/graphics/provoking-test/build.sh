#!/bin/bash
# SPDX-License-Identifier: MIT
set -eu
umask 077
cd "$(dirname "$0")"
d=$(mktemp -d)
trap 'rm -rf "$d"' EXIT
mkdir -p "$d/lib/arm64-v8a" "$d/classes"
src=.
name=provoking
flags=()
if [[ "${2:-}" == "--lines" ]]; then
  src=line
  name=linesample
  flags=(-DPACIFIC_LINE_TEST)
elif [[ $# != 1 ]]; then
  echo "Expected an output directory and optional --lines" >&2
  exit 2
fi
tools=("$ANDROID_NDK_HOME"/toolchains/llvm/prebuilt/*/bin)
compiler=("$ANDROID_NDK_HOME"/shader-tools/*/glslc)
for stage in vert frag; do
  shader="flat.$stage"
  if [[ $stage == vert ]]; then shader="$src/$shader"; fi
  "${SHADER_TOOLS:-${compiler[0]%/*}}/glslc" --target-env=vulkan1.1 -mfmt=c "$shader" -o "$d/$stage.inc"
done
export PATH="$JAVA_HOME/bin:$BUILD_TOOLS:$PATH"
"${tools[0]}/aarch64-linux-android34-clang++" -std=c++17 -O2 -Wall -Werror -fvisibility=hidden \
  -fno-exceptions -fno-rtti -static-libstdc++ -shared -fPIC -I"$d" ${flags[@]+"${flags[@]}"} probe.cpp -landroid -lvulkan -llog \
  -Wl,--no-undefined,-s,-soname,lib${name}.so -o "$d/lib/arm64-v8a/lib${name}.so"
javac --release 11 -cp "$ANDROID_JAR" -d "$d/classes" "$src/Probe.java"
java -cp "$BUILD_TOOLS/lib/d8.jar" com.android.tools.r8.D8 --min-api 34 --lib "$ANDROID_JAR" \
    --output "$d" "$d"/classes/org/gorevival/xr14/$name/*.class
aapt2 link -I "$ANDROID_JAR" --manifest "$src/AndroidManifest.xml" -o "$d/base.apk"
(cd "$d"; zip -q base.apk classes.dex lib/arm64-v8a/lib${name}.so)
zipalign -p 4 "$d/base.apk" "$d/aligned.apk"
apksigner sign --ks "$1/guest.keystore" --ks-pass pass:android --out "$1/$name.apk" "$d/aligned.apk"
apksigner verify "$1/$name.apk"
