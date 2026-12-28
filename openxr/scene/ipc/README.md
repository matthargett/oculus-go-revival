# Prism on Android 14 with the system Vulkan driver and OpenXR loader

This guest client loads the original 1.1.65 Khronos AAR library, which
discovers the Android runtime. It has no VrApi dependency, bundled
driver or compositor. The projection contains two 1280 × 1440 swapchains.
Re-recording mask-3 draws every frame avoids the A530 replay hazard.
Both intermediate attachments use full-coverage draws with DONT_CARE.
The ray pass, six-sample screen-space bounce and resolve retain their
original GLSL and animation. One command buffer covers the stereo pair.

## Private build

Use the toolchain from [Prism](../README.md) with the Android 34 SDK,
NDK r30 and a compatible glslc and spirv-val. Set OPENXR_INCLUDE to
the generated Khronos include directory containing openxr/openxr.h.
Set KHR_LOADER to the extracted arm64-v8a/libopenxr_loader.so from the
Khronos OpenXR 1.1.65 Android AAR. The output directory must have an
expendable local guest.keystore like the [service](../../../platform/pacific/monado/service/README.md).

```sh
bash build.sh "$PRIVATE"
python3 -B -m unittest test_verify
```

The script verifies the native renderer inputs and patches temporary
copies, preserving the older builds. Use the format-list Android 14 RAM
guest with the out-of-process Monado service. Stage native.apk in the
private guest APK directory. Set up the display and service first.
Use the same client controls on both sides of any comparison. Our 72 Hz
profile uses IPC setting 43 in the temporary apptest directory.

## Three separate launches

Queue a separate copy of run.sh in the guest for each entry. The script
uses activity extras to avoid changes to system properties. A direct
launch can also read debug.go.ffr and debug.go.center for omitted extras.

| Test | inner | check | linear |
| --- | ---: | ---: | ---: |
| Readback | 1280 | 1 | 0 |
| Full shading | 1280 | 0 | 0 |
| Foveated shading | 768 | 0 | 0 |

Leave center at 10. Linear=1 disables the density mapping at reduced
inner widths. The intermediate height is 9/8 of the inner width.
A reduced-resolution run still resolves both complete eyes.
The activity asks for an sRGB swapchain with mutable format. The native
UNORM render view preserves the display codes computed by Prism, as
Chromium does with its Android sRGB XR target. Monado can then sample
the layer in linear light. This tests the color handoff and does not
require bitwise identity between different shader compilers.

```sh
python3 -B verify.py --check prism-check.log
python3 -B verify.py prism-1280.log
python3 -B verify.py --inner 768 prism-768.log
```

Capture mode copies one horizontal row from both final swapchains before
release on frames 7, 14 and 20. The first and third read the same row.
Require detail, disparity and a changed hash in each eye. These rows do
not prove full-field visual correctness. Timing mode omits the readback
buffer, copy usage, transfer commands and capture fence wait. Its ten
seconds of intervals begin after a five-second warm-up and count calls
that submitted a stereo layer through xrEndFrame. Collect Monado and
SurfaceFlinger logs separately to measure fresh pairs, timewarps and
missed presentations. Keep the entire guest and its signing key private.

## Splitting the shading passes

`PRISM_SPLIT=1 bash build.sh OUT` gives `native-split.apk` (with `PRISM_RUNG=n`,
`native-rn-split.apk`). It reads two more launch extras, `--ei split N` (1 to 64) and
`--ei splitmode M` (0 render passes, 1 scissored draws, 2 scissored draws with a timestamp
query between), and logs `PrismSplit split=N mode=M`. `split.py` explains why. The pixels
are the same in every mode; with `split 1` the frame is recorded as in the pinned build
apart from a dynamic scissor. Built on 29 December 2026 and not yet run on a headset.
