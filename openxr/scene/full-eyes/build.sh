#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-only
# Stage test-only sources into a private build tree. The normal build stays unchanged.
set -euo pipefail
umask 077
here=$(cd "$(dirname "$0")" && pwd)
src=${SCENE_SRC:-$(cd "$here/.." && pwd)}
src=$(cd "$src" && pwd)
: "${SHADER_TOOLS:?absolute path to glslc and spirv-val}"
: "${HYPERXR:?native/openxr-runtime with OpenXR headers}"
: "${MARLIN_LIBS:?private Pixel Vulkan bridge directory}"
out=${1:?usage: build.sh PRIVATE_OUTPUT_DIRECTORY}
mkdir -p "$out"
out=$(cd "$out" && pwd)
dir=$out/eye-test
export LOADER_BUILD=${LOADER_BUILD:-"$src/../loader/build"}
mkdir -p "$dir/dawn" "$out/dawn-inputs"
cp "$src"/*.glsl "$src"/{prism.h,quality.h,gles.cpp,vulkan.cpp,prism.cpp,shaders.py} "$dir/"
cp "$src/dawn"/{stereo.h,start.h,renderer.cpp,prism.wgsl,fetch.py} "$dir/dawn/"
cp "$here"/{verify.h,gl-check.h,vk-check.h} "$dir/"
for file in AndroidManifest.xml build.sh dawn/build.sh; do
    sed -e 's/org\.gorevival\.prism/org.gorevival.prism.eyes/g' \
        -e 's/label="Prism/label="Eye Check/g' "$src/$file" >"$dir/$file"
done
(cd "$dir" && patch -f -s -p1 <"$here/instrument.patch")
"$SHADER_TOOLS/glslc" --target-env=vulkan1.1 -O "$here/check.comp" -o "$dir/check.spv"
"$SHADER_TOOLS/spirv-val" --target-env vulkan1.1 "$dir/check.spv"
python3 -B - "$dir" <<'PY'
from pathlib import Path
import struct,sys
root=Path(sys.argv[1])
words=struct.iter_unpack('<I',(root/'check.spv').read_bytes())
(root/'check.h').write_text('constexpr uint32_t eyeShader[] = {' + ','.join(hex(i) for i, in words) + '};\n')
PY
bash "$dir/build.sh" all
if [ -n "${DAWN_CACHE:-}" ]; then
    # Reuse pinned downloads. Never change the input cache.
    for file in dawn.tar.gz headers.tar.gz dawn-license.txt; do
        cp "$DAWN_CACHE/$file" "$out/dawn-inputs/"
    done
fi
DEBUG_KEYSTORE="$dir/build/debug.keystore" DAWN_BUILD="$out/dawn-inputs" \
    SCENE_SRC="$dir" bash "$dir/dawn/build.sh" demo
for name in pixel gles dawn; do
    folder="$dir/build"
    if [[ $name == dawn ]]; then folder=$out/dawn-inputs; fi
    cp "$folder/prism-$name.apk" "$out/eyes-$name.apk"
    "$BUILD_TOOLS/apksigner" verify "$out/eyes-$name.apk"
    "$BUILD_TOOLS/aapt" dump badging "$out/eyes-$name.apk" | sed -n '1p'
done
