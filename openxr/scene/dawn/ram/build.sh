#!/bin/sh
# SPDX-License-Identifier: GPL-2.0-only
set -eu
: "${CC25:?absolute NDK path to aarch64-linux-android25-clang}"
: "${DAWN_BUILD:?absolute path to the Dawn inputs unpacked with dawn/fetch.py}"
here=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
src=$(dirname "$here")
repo=${REPO:-$(cd "$here/../../../.." && pwd)}
out=${1:?supply an output directory}
mkdir -p "$out"
python3 -B - "$src/prism.wgsl" "$out/shader.h" "$DAWN_BUILD/arm64-v8a/libwebgpu_dawn.a" <<'PY'
from pathlib import Path
import hashlib
import sys
wgsl, header, lib = map(Path, sys.argv[1:])
if hashlib.sha256(lib.read_bytes()).hexdigest() != "6d77c0032dfbd5f5af35e0dabcf31658ab84f7ceeeb68e54b1f0faa92df250e4":
    raise SystemExit("Unexpected Dawn static library. Use this tree's dawn/fetch.py.")
header.write_text('constexpr const char prismShader[] = R"wgsl(' + wgsl.read_text() + ')wgsl";\n')
PY
case ${2:-vulkan} in
vulkan)
    loader=${VK_CTS_LOADER:-"$repo/vulkan/marlin/cts/loader.c"}
    if [ ! -f "$loader" ]; then
      echo 'Set VK_CTS_LOADER to the private Vulkan CTS loader.c. See README.md.' >&2
      exit 1
    fi
    "$CC25" -mcpu=kryo -O2 -std=c11 -Wall -Wextra -Werror -fPIC -shared \
        -I"$repo/vulkan" "$loader" -llog -ldl \
        -Wl,-Bsymbolic,-soname,libgo_vk.so,-s,-z,defs,--as-needed -o "$out"/libgo_vk.so
    set -- -DPRISM_DAWN_VULKAN_ONLY -Wl,--wrap=dlopen
    file=probe.cpp
    bin=go-dawn
    ;;
gles)
    : "${HYPERXR:?native/openxr-runtime with Khronos headers}"
    set -- -I"$HYPERXR/include" -lEGL -lGLESv3
    file=gles-probe.cpp
    bin=go-dawn-gles
    ;;
*) echo 'Expected build.sh OUT [vulkan|gles]' >&2; exit 2 ;;
esac
"${CC25}++" -std=c++20 -O2 -mcpu=kryo -fPIE -pie -static-libstdc++ \
    -isystem "$DAWN_BUILD"/dawn-headers/include -I"$repo/openxr/scene" -I"$src" -I"$out" \
    -ffunction-sections -fdata-sections -fno-rtti -fno-exceptions \
    -Wl,--gc-sections,--no-undefined,--exclude-libs,ALL,-s,--as-needed \
    -Wl,--wrap=__android_log_print \
    "$here/$file" "$DAWN_BUILD"/arm64-v8a/libwebgpu_dawn.a -ldl -lz "$@" -o "$out/$bin"
cp "$DAWN_BUILD/dawn-license.txt" "$out/"
