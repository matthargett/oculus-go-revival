# App-visible graphics on Pacific

Launch an ordinary arm64 app in the Android 14 guest. No root, network,
OpenXR runtime, driver override, package whitelist or special permission
is needed. This one-shot inventory writes tagged diagnostics to logcat.
It renders a dark window for a short interval. Keep the headset stationary
and off the user's face.

## Build and run

Set ANDROID_NDK_HOME to NDK r30, JAVA_HOME to JDK 17, BUILD_TOOLS to
Android SDK build tools 34 and ANDROID_JAR to an SDK android.jar (API
25 or later). Build in this directory. The script creates an ignored
local debug key. Use a fresh diagnostic package only in a test environment.

```sh
bash build.sh
python3 -B test_report.py
adb install -r capabilities.apk
adb shell am start -W -n org.gorevival.xr14.cap/.Probe
```

Collect one launch from CAPBEGIN through CAPDONE with the GoCapabilities
tag, including all CAPDATA chunks. The Pacific framework supervisor routes
this tag to its private fw-start stream. On Android with logcat, use
`adb logcat -d -s GoCapabilities:I` on an isolated launch. Preserve the
tag in the input. Stop the diagnostic after completion.

```sh
adb shell am force-stop org.gorevival.xr14.cap
python3 -B report.py SINGLE_LAUNCH.log > inventory.json
```

The decoder checks ordering, chunk counts and gzip integrity. Keep raw
logs private. Review JSON before sharing. The schema omits device UUIDs,
serials, build fingerprints and paths. Vulkan vendorID and deviceID are
GPU model codes.

## What the report establishes

- Vulkan reports global extensions in this app's namespace, the loader
  version, each physical device, core 1.0 limits and features, 1.1 features
  and selected properties when available, queue families, memory, surface
  formats and present modes. The test requests up to Vulkan 1.1.
  Per-format feature masks cover 184 defined core 1.0 formats plus 34
  promoted YCbCr formats for 1.1. Memory heaps are advertised capacities.
  A successful external-memory query checks one 64×64 RGBA hardware
  buffer's allocation and property lookup. Actual image import and
  synchronization need separate tests.
- EGL reports configs and extensions. Test an ES 3 pbuffer by clearing
  magenta and reading one pixel. Numeric masks, errors and enumerants
  follow the EGL, GL and Vulkan headers. EGL_SUCCESS is 12288. GL_NO_ERROR
  and VK_SUCCESS are both zero.
- When [mutable render buffers](https://registry.khronos.org/EGL/extensions/KHR/EGL_KHR_mutable_render_buffer.txt)
  are advertised, request an RGB8 ES 3 window config with the mutable bit
  (0x1000). Compare EGL_RENDER_BUFFER on the surface (requested) and
  current context (active) before and after the swap. Back buffer is
  12420 and single buffer is 12421. If single mode is confirmed and
  [auto-refresh](https://registry.khronos.org/EGL/extensions/ANDROID/EGL_ANDROID_front_buffer_auto_refresh.txt)
  is available, enable it, update an 8×8 patch 72 times at nominal 60 Hz
  and disable it. Request the back buffer again, swap and verify both
  values. The sequence is independent of panel frequency. The EGL window
  and context are then destroyed.
- flushCpuNs measures only CPU submission time for each glFlush. The loop
  does not count displayed updates, GPU completion, scanout, tearing or
  latency. Normal presentation histories may omit front-buffer writes.
  Require independent visual or display evidence before making latency
  claims. Advertised Vulkan multiview and format bits alone cannot prove
  correct stereo replay or browser compatibility.

## Go hardware baseline

[Captured inventory](results/go-android14.json) from the Android 14
sailfish RAM guest on a Pacific, Linux 4.4.302, Adreno 530. The Vulkan
loader reports 1.3.0. The GPU exposes 1.1.87. The 1440 × 2434 extent is
the activity window with system UI. It is not an eye resolution.

The driver advertised 68 mutable EGL configs. Config 5 switched from back
to single and back. Auto-refresh enabled and disabled successfully. The
context already reported SINGLE before the first swap. Do not use that
query as a release fence. For 72 small writes, median / p95 / max CPU
flush times were 0.373 / 0.862 / 3.225 ms. The physical panel stayed at
72 Hz even with a 60 Hz vote, which caused a 36 Hz Android render rate.
