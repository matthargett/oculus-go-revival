# Prism WGSL on a standalone Android arm64 runtime

Run this offscreen smoke test before bringing up Java, the OpenXR loader or a compositor.
It asks Dawn for a Vulkan adapter, checks 256 WGSL compute results, then draws the scene,
bounce and resolve passes in `prism.wgsl`. Each pass draws one eye at a time. The
readback checks opacity, nonblack coverage and stereo differences at 1024² per eye.
Both eye hashes must change at t=1 and return to their original values at t=0. The
poses use a fixed 63.5 mm eye separation. This test does not measure tracking,
presentation, hardware multiview or sustained frame rate.

From the repository root, set `CC25` to the NDK toolchain's absolute path to
`aarch64-linux-android25-clang`. The build also needs the private Vulkan CTS loader
at `vulkan/marlin/cts/loader.c`. Set `VK_CTS_LOADER` to that file in a separate
checkout of commit `619ff085fdbbb3c36121c6c8d8a9a664ea7ff1b8` if necessary.

```sh
export REPO="$PWD"
export DAWN_BUILD="$REPO/openxr/scene/build/dawn-inputs"
mkdir -p "$DAWN_BUILD"
(cd "$DAWN_BUILD" && python3 "$REPO/openxr/scene/dawn/fetch.py" demo)
openxr/scene/dawn/ram/build.sh "$REPO/openxr/scene/build/ram"
```

Reuse an existing populated `DAWN_BUILD` to skip downloads. Stage `go-dawn`,
`dawn-license.txt` and `libgo_vk.so` from the output directory in a private
test root with Bionic, liblog, the Pixel Vulkan HAL as `libmarlin.so` and its
dependencies. Include these libraries in the process's `LD_LIBRARY_PATH`. The
binary redirects Dawn's Vulkan loader request to the private HAL adapter. Leave
the system Vulkan loader in place. Run `./go-dawn` with stdout and stderr captured.
Expect exit code 0 and `dawn end PASS`. Retain the license alongside the binary.

## Dawn GLES multiview and EGLImage

For the APK renderer path, set `HYPERXR` as in the scene build, retain the same
`DAWN_BUILD`, then run the following command from the repository root.

```sh
openxr/scene/dawn/ram/build.sh openxr/scene/build/ram-dawn-gles gles
```

Run `go-dawn-gles` with Bionic and the stock GLES/EGL stack. This variant uses
the actual `renderer.cpp` and `stereo.h` multiview path. The probe allocates six
RGBA8 GL_TEXTURE_2D textures in the current context, three per eye. The renderer
imports them via EGL_GL_TEXTURE_2D_KHR and Dawn's WrapExternalEGLImage. Each
frame resolves to a different left/right pair, then reads back the original GL
textures. The same stereo, animation and coverage checks apply. Expect exit
code 0 and `Dawn GLES end PASS`. This checks GL texture sharing within one
process. There is no gralloc, Surface, hardware buffer or compositor handoff.
This GLES path needs neither the CTS loader nor a Vulkan HAL. Keep
`dawn-license.txt` alongside the binary.
