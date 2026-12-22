# Full-resolution Prism eye check

A 1280 × 1440 swapchain alone does not prove full shading. With the default
sample budget Prism shades only 384 × 432 at that aspect ratio. This diagnostic
requests 1280 × 1440 for the scene, lighting and resolve, with foveation off.
That is 1,843,200 samples per eye, the size of half the Go's 2560 × 1440 panel.
Lens distortion and the runtime's recommended eye size are separate issues.

## APKs

Use the normal [scene](../README.md) and [Dawn](../dawn/README.md) build
environment, including `SHADER_TOOLS`, `HYPERXR`, the Android toolchain, a
built OpenXR loader and the private `MARLIN_LIBS` directory. Optionally set
`DAWN_CACHE` to a directory with the three pinned files downloaded by
`dawn/fetch.py demo`. Run from the repository root with a private output
directory outside the repository.

```sh
openxr/scene/full-eyes/build.sh "$OUT"
```

The script patches a private copy of the APK sources, signs and verifies three
separate diagnostic packages. It leaves regular installs, renderer defaults and
debug properties alone. Keep the private driver and all containing binaries
local.

| APK | Package |
|---|---|
| eyes-pixel.apk | org.gorevival.prism.eyes |
| eyes-gles.apk | org.gorevival.prism.eyes.gles |
| eyes-dawn.apk | org.gorevival.prism.eyes.dawn |

Launch the selected package's `android.app.NativeActivity` on a device with a
working OpenXR runtime. Capture `Prism` logcat entries from that process. For
example, after installing the GLES diagnostic and waking the headset, run

```sh
adb shell am start -W -n org.gorevival.prism.eyes.gles/android.app.NativeActivity
adb logcat -d -s Prism:I | grep FULL_EYES
```

On the first rendered frame the app checks the signed eye baseline projected
onto the left eye's local X axis. It must be between 35 and 95 mm. A 3DoF
runtime can supply this spacing without tracking head translation.

- GLES and Dawn GLES query both array texture sizes and the acquired eye
  textures, then read the two lighting layers and both resolved eyes. Dawn
  reads the original EGLImage-backed textures.
- Vulkan uses a compute dispatch on the graphics queue to check both source
  layers and both swapchain views with `textureSize` and `texelFetch`. The
  swapchains already request sampled usage. The check restores the original
  image layouts and waits on the submission fence before inspecting results.
- All four RGBA8 planes must be opaque with a nonblack majority. More than
  0.1% of left/right pixels must differ, both before and after resolve. Each
  output must be closer to its own lighting layer than to the opposite layer.
  Its mean absolute RGB error must be at most one 8-bit step per channel.
- Look for `FULL_EYES PASS xrEndFrame views=2 rect=1280x1440` in the same run.
  This is emitted only after both releases and successful frame submission.

Readback adds about 28 MiB and a CPU wait to the first frame. Use the regular
APKs for timing with `debug.go.eye=1280`, `debug.go.eye_height=1440` and
`debug.go.ffr=0`. Neither readback nor successful submission checks the
compositor's final eye mapping, distortion, tracking latency or scanout.

## Standalone native tests

Use the same dependencies as [native GLES](../ram/README.md),
[native Vulkan](../ram/vk/README.md) and [Dawn](../dawn/ram/README.md).
Set `CC25` to the NDK's absolute path to `aarch64-linux-android25-clang` and
`DAWN_BUILD` to the unpacked Dawn inputs. Run

```sh
openxr/scene/full-eyes/ram.sh "$OUT"
```

| Program | Rendering path | Preview basename |
|---|---|---|
| go-gles | GLES multiview | prism-full-gles.ppm |
| vk-prism | Vulkan multiview | prism-full-vulkan.ppm |
| go-dawn-gles | Dawn GLES multiview and EGLImage | prism-full-dawn-gles.ppm |
| go-dawn | Dawn Vulkan, two draws per pass | prism-full-dawn-vulkan.ppm |

Each renders a fixed stereo pose at animation times 0, 1 and 0 seconds. Each
eye's hash must change then repeat. The probes also compare lighting and
resolve pixels at full resolution. They use private targets and make no
OpenXR calls. Runtime libraries, including the private Vulkan HAL where
applicable, are still required.

If `/data/local/tmp` already exists and is writable, the first frame is
exported as a 2560 × 1440 binary PPM with the left eye first. Files are
created exclusively and existing previews are skipped. The probes never
mount a partition. Missing export access does not invalidate pixel checks.

## Host checks

```sh
c++ -std=c++17 -O2 -Iopenxr/scene openxr/scene/full-eyes/test.cpp -o "$OUT/test-eyes"
"$OUT/test-eyes"
```

Checks cover the default sample budget, full shading, signed eye separation,
duplicated and swapped eyes, alpha, black output and excessive resolve error.
