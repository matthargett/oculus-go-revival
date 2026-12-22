#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-only
set -euo pipefail
umask 077
here=$(cd "$(dirname "$0")" && pwd)
src=${SCENE_SRC:-$(cd "$here/.." && pwd)}
src=$(cd "$src" && pwd)
export REPO=${REPO:-$(cd "$src/../.." && pwd)}
: "${DAWN_BUILD:?directory of pinned Dawn inputs unpacked by fetch.py}"
out=${1:?usage: ram.sh PRIVATE_OUTPUT_DIRECTORY}
mkdir -p "$out"
out=$(cd "$out" && pwd)
dir="$out/offscreen"
mkdir -p "$dir"/{ram/vk,dawn/ram}
cp "$src"/*.glsl "$src"/{prism.h,quality.h,gles.cpp,vulkan.cpp,shaders.py} "$dir/"
cp "$src"/ram/{probe.cpp,build.sh} "$dir/ram/"
cp "$src"/ram/vk/{prism.cpp,vk-smoke.c,build.sh,*.patch} "$dir/ram/vk/"
cp "$src"/dawn/{stereo.h,start.h,renderer.cpp,prism.wgsl} "$dir/dawn/"
cp "$src"/dawn/ram/{probe.cpp,gles-probe.cpp,build.sh} "$dir/dawn/ram/"
cp "$here"/{verify.h,preview.h,gl-check.h} "$dir/"
cp "$here"/{verify.h,preview.h,gl-check.h} "$dir/dawn/"
(cd "$dir" && patch -f -s -p1 <"$here/ram.patch")
bash "$dir/ram/build.sh" "$dir/out-gl"
PRISM_SCENE="$dir" bash "$dir/ram/vk/build.sh" "$dir/out-vk"
bash "$dir/dawn/ram/build.sh" "$dir/out-dawn" gles
bash "$dir/dawn/ram/build.sh" "$dir/out-dawn" vulkan
cp "$dir/out-gl/go-gles" "$out/"
cp "$dir/out-vk/bin/prism" "$out/vk-prism"
cp "$dir/out-vk/bin/libnativewindow.so" "$out/"
cp "$dir/out-dawn"/{go-dawn,go-dawn-gles,libgo_vk.so,dawn-license.txt} "$out/"
