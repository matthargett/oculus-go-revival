#!/bin/sh
set -eu
base=$(cd "$(dirname "$0")" && pwd)
out=${1:-"$base/build"}
REPO=$(cd "${REPO:-$base/../../../..}" && pwd)
if [ -z "${CC25:-}" ]; then
    : "${ANDROID_NDK_HOME:?Set ANDROID_NDK_HOME or CC25}"
    set -- "$ANDROID_NDK_HOME"/toolchains/llvm/prebuilt/*/bin
    test "$#" -eq 1
    CC25="$1/aarch64-linux-android25-clang"
fi
if [ -z "${SHADER_TOOLS:-}" ]; then
    : "${ANDROID_NDK_HOME:?Set ANDROID_NDK_HOME or SHADER_TOOLS}"
    set -- "$ANDROID_NDK_HOME"/shader-tools/*
    test "$#" -eq 1
    SHADER_TOOLS=$1
fi
SHADER_TOOLS=$(cd "$SHADER_TOOLS" && pwd)
vulkan="$REPO/vulkan"
here="$vulkan/marlin"
mkdir -p "$out"
out=$(cd "$out" && pwd)
obj="$out/obj"
bin="$out/bin"
mkdir -p "$obj" "$bin"
export TMPDIR="$obj"
for stage in vert frag; do
    "$SHADER_TOOLS/glslc" --target-env=vulkan1.1 -O "$here/stereo.$stage" -o "$obj/$stage.spv"
    "$SHADER_TOOLS/spirv-val" --target-env vulkan1.1 "$obj/$stage.spv"
done
"$SHADER_TOOLS/glslc" --target-env=vulkan1.1 -O -DDUAL_PASS "$here/stereo.vert" -o "$obj/pair.spv"
"$SHADER_TOOLS/spirv-val" --target-env vulkan1.1 "$obj/pair.spv"
python3 -B - "$obj" <<'PY'
from pathlib import Path
import struct,sys
out = Path(sys.argv[1])
with (out / "shaders.h").open("w") as f:
    for stage in ("vert", "frag", "pair"):
        words = struct.iter_unpack("<I", (out / (stage + ".spv")).read_bytes())
        print("static const uint32_t " + stage + "_spv[] = {", file=f)
        for (word,) in words:
            print(f"    0x{word:08x},", file=f)
        print("};", file=f)
PY
if grep -q GO_VK_ONE_SUBMISSION "$here/draw.h"; then
    cp "$here/draw.h" "$obj/draw.h"
else
    patch -f -s -o "$obj/draw.h" "$here/draw.h" < "$base/one-shot.patch"
fi
set -- -std=c11 -O2 -mcpu=kryo -Wl,-s -Wl,--build-id=none -Wall -Wextra -Werror
"$CC25" "$@" -fPIC -shared "$here/bridge.c" -Wl,-soname,libnativewindow.so \
    -Wl,--version-script="$here/exports.map" -Wl,-z,defs -ldl -o "$bin/libnativewindow.so"
"$CC25" "$@" -I"$obj" -I"$vulkan" -I"$here" "$base/vk-smoke.c" -ldl -o "$bin/vk-smoke"
scene=${PRISM_SCENE:-"$REPO/openxr/scene"}
if [ -n "${PRISM_SCENE:-}" ] || [ -f "$scene/vulkan.cpp" ]; then
    scene=$(cd "$scene" && pwd)
    mkdir -p "$obj/build"
    cp "$scene"/scene.glsl "$scene"/bounce.glsl "$scene"/resolve.glsl "$obj/"
    (cd "$obj" && python3 -B "$scene/shaders.py" "$SHADER_TOOLS")
    patch -f -s -o "$obj/offscreen.inc" "$scene/vulkan.cpp" < "$base/prism-offscreen.patch"
    "$CC25" -std=c11 -O2 -mcpu=kryo -Wall -Wextra -Werror -DPRISM_OFFSCREEN -I"$vulkan" -c "$base/vk-smoke.c" -o "$obj/hal.o"
    "$CC25"++ -std=c++17 -O2 -mcpu=kryo -Wl,-s -Wl,--build-id=none -Wall -Wextra -Werror \
        -Wno-missing-field-initializers -fno-exceptions -fno-rtti -nostdlib++ -I"$obj" -I"$vulkan" -I"$scene" \
        "$base/prism.cpp" "$obj/hal.o" -ldl -lm -o "$bin/prism"
else
    echo "Skipping Prism. Set PRISM_SCENE to the renderer source directory." >&2
fi
