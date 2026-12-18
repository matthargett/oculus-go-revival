# Testing Android 14 hardware buffers with system GLES

This probe checks whether a GLES shader can write through EGLImage imports
into memory that Android's hardware buffer API can read coherently.
Allocation alone cannot establish this. It uses the public API 34 ARM64
libraries and the system dynamic linker. No APK, replacement loader, local
bionic or custom EGL dispatch is required.

Build with `ANDROID_NDK_HOME` set and run `bash build.sh OUTPUT`.
Stage the resulting executable in the Android 14 lab's RAM filesystem and
run as shell UID 2000 inside the framework environment with the graphics
allocator and EGL driver active.

1. Create an ES 3 pbuffer context. Allocate two independent, single-layer
   1280 × 1440 RGBA8 buffers with GPU framebuffer, GPU sampled image and
   CPU read usage. Import each via `eglGetNativeClientBufferANDROID`,
   `eglCreateImageKHR` and `glEGLImageTargetTexture2DOES`.
2. Draw a full-size triangle per eye. Every pixel encodes its unique
   coordinates, eye and pass number. Wait for GPU completion, lock each
   buffer for CPU read and compare all 3,686,400 visible pixels. Skip row
   padding according to the actual stride. Accept only a consistent direct
   or reversed Y order across both eyes and passes. The log reports which
   order matched, alongside the number of mismatches in each direction.
3. If `GL_OVR_multiview2` supports two views, draw a different pattern with
   a single draw into a GL-owned RGBA8 texture array. Verify the framebuffer
   reports two views. Blit the two layers separately to the imported eye
   buffers and repeat the CPU check. The extra pass bit catches stale data.

The optional `--ahb-array` run substitutes a GPU-only two-layer AHardwareBuffer
for the ordinary GL array when `GL_EXT_EGL_image_storage` is also available.
That mode imports the array with `glEGLImageTargetTexStorageEXT`. It never
CPU-locks a layered buffer. Only the two single-layer destinations are locked.

Expect `AHB_GL PASS direct`, then `AHB_GL PASS GL-array` or an explicit skip.
The optional mode prints `AHB_GL PASS AHB-array` on success or exits 77 if
required extensions are absent. Probe errors exit 1. Check the reported GPU
before interpreting the result as hardware acceleration.

| Pass | Direct row hashes, L / R | Reversed row hashes, L / R |
| --- | --- | --- |
| Separate draws | 7cbbbdc5 / 563bbdc5 | dc8dfdc5 / d68dfdc5 |
| Multiview | eabbbdc5 / b53bbdc5 | da8dfdc5 / 388dfdc5 |

These expected hashes use FNV-1a over visible little-endian RGBA words.
Each pixel is checked separately. The test uses a blocking `glFinish` and
CPU locks intentionally. It does not measure frame pacing or exercise
cross-process fences, scanout, an Android Activity or OpenXR.

## Observed on the Go

The temporary 4.4 boot with Android 14 system EGL 1.5 and the Pixel driver
identified Adreno 530, GLES 3.2 V@384.0 and six supported multiview views.
Both invocations completed successfully. The ordinary GL array and the
imported two-layer AHB both produced the expected multiview hashes. The
single-layer buffers had stride 1280. All four stereo checks matched the
direct row order, with zero mismatches across 14,745,600 pixel comparisons.
This includes the two direct passes repeated in the two processes.
