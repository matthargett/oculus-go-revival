#!/bin/bash
# SPDX-License-Identifier: GPL-3.0-only
# Collect the licence texts of everything linked into the binaries build.sh makes.
#   bash licenses.sh DAWN LOADER_AAR OUT_FILE
set -euo pipefail
dawn=$1 aar=$2 out=$3
bar='=============================================================================='
cat >"$out" <<'HEAD'
Licences of the code linked into the binaries of this release and of the test
files in cts.zip. The programs themselves (the two Prism clients' own sources) are
GPL-3.0-only, in the repository this release belongs to. No GPU driver, firmware or
other vendor file is included.
HEAD
add() { [[ -f $dawn/$2 ]] || { echo "missing licence: $2" >&2; exit 1; }
  printf '\n%s\n%s\n%s\n' "$bar" "$1" "$bar" >>"$out"; cat "$dawn/$2" >>"$out"; }
add 'Dawn and Tint' LICENSE
add 'V8 (with its bundled third-party code)' third_party/v8/src/LICENSE
add 'abseil-cpp' third_party/abseil-cpp/LICENSE
add 'SPIRV-Tools' third_party/spirv-tools/src/LICENSE
add 'SPIRV-Headers' third_party/spirv-headers/src/LICENSE
add 'Vulkan-Headers' third_party/vulkan-headers/src/LICENSE.md
add 'Vulkan Memory Allocator' third_party/vulkan_memory_allocator/LICENSE.txt
add 'zlib' third_party/zlib/LICENSE
add 'minizip' third_party/minizip/LICENSE
add 'simdutf' third_party/simdutf/LICENSE
add 'highway' third_party/highway/src/LICENSE
add 'fast_float' third_party/fast_float/src/LICENSE-MIT
add 'fp16' third_party/fp16/src/LICENSE
add 'dragonbox (Boost)' third_party/dragonbox/LICENSE-Boost
add 'dragonbox (Apache-2.0 with LLVM exception)' third_party/dragonbox/LICENSE-Apache2-LLVM
add 'cpu_features' third_party/cpu_features/src/LICENSE
add 'perfetto' third_party/perfetto/LICENSE
add 'llvm-libc' third_party/llvm-libc/src/LICENSE.TXT
add 'libc++' third_party/libc++/src/LICENSE.TXT
add 'libc++abi' third_party/libc++abi/src/LICENSE.TXT
add 'libunwind' third_party/libunwind/src/LICENSE.TXT
add 'node-addon-api' third_party/node-addon-api/LICENSE.md
add 'node-api-headers' third_party/node-api-headers/LICENSE
add 'WebGPU conformance tests (gpuweb/cts), in cts.zip' third_party/webgpu-cts/LICENSE.txt
add "PartitionAlloc, and Chromium's build support code (Chromium licence)" buildtools/LICENSE
printf '\n%s\n%s\n%s\n' "$bar" 'Khronos OpenXR loader for Android (libopenxr_loader.so in the APKs)' "$bar" >>"$out"
unzip -p "$aar" META-INF/LICENSE >>"$out"
