# Pacific RAM Vulkan diagnostics

The small worker runs the Pixel Vulkan 1.1.87 HAL directly. The optional
Prism worker uses the renderer in `openxr/scene`. No Android surface, OpenXR
runtime, display, input or media service participates in these tests.

## Build locally

Run from the repository root. Set `ANDROID_NDK_HOME` to the NDK and
`SHADER_TOOLS` to the directory containing `glslc` and `spirv-val` if the
NDK lacks those tools. Tested with NDK r30 Clang and r27d shader tools.

```sh
sh openxr/scene/ram/vk/build.sh build/pacific-vk
```

If the source tree lacks Prism, supply `PRISM_SCENE` pointing to the
directory containing its `vulkan.cpp`, `quality.h`, `shaders.py` and GLSL.
Otherwise the script builds only the smoke worker and shim. Both patches
apply to disposable files under the output directory. The one-shot patch
changes the benchmark to one fenced submit. The offscreen patch replaces
OpenXR device setup and swapchain acquisition with HAL dispatch, two
private images and a host readback. It preserves the original shaders,
pipeline creation, descriptor setup and draw code.

## Run in the RAM lab

Use the launcher to run `bin/vk-smoke` or `bin/prism` as UID 2000, with
stderr captured and an outer timeout covering driver initialization.
Both use a three-second fence timeout. Provide a private library search
path containing the built `bin/libnativewindow.so` shim and the same
arm64 libs as the Pixel bridge. These include `libmarlin.so`,
`libmarlinhw.so`, `libadreno_utils.so`, `libgsl.so`, `libllvm-glnext.so`,
`libcutils.so`, `libsync.so` and `libc++.so`. Also supply the Go's
`linker64`, `libc.so`, `libdl.so`, `libm.so`, `liblog.so` and `libz.so`.
Keep vendor libraries local.

- `vk-smoke` runs a two-layer, 640 × 640 multiview draw. `vk-smoke pair`
  uses separate passes. Expect zero RGBA mismatches against the CPU
  pattern and byte-wise FNV-1a hashes `f6e1ddc5` and `c7ceddc5`.
- `prism` runs scene and bounce in multiview at 384 × 384, then resolves
  each eye at 1024 × 1024. It uses a fixed pose with 63.5 mm IPD. It
  checks opacity, coverage and stereo differences and verifies that
  advancing the animation by one second changes both hashes and returning
  to time zero restores both. Hashes here are word-wise, matching the Dawn
  diagnostic. No cross-API hash equality is assumed.

Readback serializes every frame. This tests correctness and repeatability,
and cannot establish frame pacing or motion-to-photon latency.
