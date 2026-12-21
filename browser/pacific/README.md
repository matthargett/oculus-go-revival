# Android 14 WebGPU and WebXR smoke test

The [native driver inventory](GATES.md) cannot establish whether a browser
will create a GPU device or submit an immersive frame. This experiment
tests those steps separately with an offline loopback page. The app
requires only INTERNET and listens on 127.0.0.1 for up to 50 seconds
with a fresh random port and route. No external site or Play service is
required for the page.

## Run the test

Use Python 3, Node 18+, a JDK 17 and Android SDK platform 34 with
Build Tools 34.0.0. Set `ANDROID_HOME` or both `ANDROID_JAR` and
`BUILD_TOOLS`. The unit tests run in Java and Node with simulated API
responses, including a failed WGSL result and a manual stereo submission.

```sh
bash test.sh
bash build.sh
```

Install the resulting debug APK `build/WebProbe.apk` in the disposable
guest alongside the browser under test. Use an isolated offline test
profile. For the supervised Pacific activity lab, stage only WebProbe.apk
in the guest's `/data/local/tmp/apks` and run `run-chrome.sh` through
the guest activity runner. The script uses temporary first-run and
background-networking switches. It exits once automatic checks finish and
stops the browser and probe. No GPU overrides or synthetic gestures are
used. A successful script exit indicates a complete report, even when
some tested features are unavailable.

For an attended test with a configured browser, issue these commands
from a guest shell instead. Leave the activity alive to use the button.

```sh
cmd activity start --user 0 -n org.gorevival.webprobe/.Main --es browser org.chromium.chrome
dumpsys activity org.gorevival.webprobe/.Main
```

Omit `--es browser org.chromium.chrome` for ContentShell. That embedder
may exclude XR support. Compare against the full browser before drawing
conclusions about the runtime.

* `listening` and `loaded` separate server startup from page delivery.
  Check `secure:true`. A first-run dialog or a timeout cannot establish
  a missing browser feature.
* `gpu`, `xr` and `binding` report JavaScript exposure. The probe requests
  both default and compatibility adapters. Each must create a device and
  return the expected 32-bit word from a WGSL compute dispatch through a
  mapped readback buffer. Check validation errors and fallback status.
  An undisclosed backend requires an independent GPU-process check.
* `immersive-vr:true` reports session availability. On Android, that can
  have multiple providers. Verify the actual runtime with loader logs.
  The [binding][spec] also needs an [experimental Blink interface][blink]
  and the [browser feature][feature]. Chrome wires the two together in
  [runtime feature setup][mapping]. Neither the launcher nor the probe
  enables that feature.
* If the checks succeed, a person can request an immersive session with
  `webgpu` and an XR-compatible device. This phase requires a genuine
  gesture and permission. `session:created` follows projection-layer
  setup. `session:30-stereo-submissions` means the page submitted two
  view descriptors per frame. It does not measure scanout, independent
  eye content, sustained performance or motion-to-photon latency.
  [Blink wraps a side-by-side image][packing] and [Android uses shared
  AHardwareBuffers and GLES][transport]. Check this entire path before
  claiming zero-copy presentation.

## Reproduce the private host volume

Use Google's [Android ARM64 snapshot 1779132][rev] and
[chrome-android.zip][zip]. This development build is intended only for
isolated testing. The zip has SHA-256
`538369195490ee95127d836d1f11d1f6e5fd30c00f4ec6d5a98ecafdb952584d`.
The signed ChromePublic APK has SHA-256
`4324252a67fa68f56835e192bdfa9160f73b22d1048241d398411327e2b37f7f`
and package `org.chromium.chrome`, version 162.0.8232.0. Verify the APK
using `apksigner verify --print-certs`. Keep the archive, browser and
donor volumes private.

With [the original services and metadata image and SquashFS 4.7.5][lab],
use a fresh output path. The script checks the input hashes, inserts
one ordinary system app outside `priv-app` and checks the complete
repacked image hash. It does not touch a device.

```sh
python3 -B stage_chrome.py "$DONOR/framework.sqfs" "$APK" "$PRIVATE/framework.sqfs"
```

The verified output is 638,570,496 bytes, SHA-256
`cb1b1f8848d9293f733e4b35438387bbda21e63b2a3e7d5b46e7ff7fa6aa428b`.
For the [host-backed RAM lab][host], select this size and digest in a
private copy of `lineage_lab.activity_volume` for the guest build and
host. Point both at this same file. Keep the original volume and the
default pins unchanged. No boot partition or installed Android image
needs modification.

### Why use a read-only volume?

The 2024-03-17 Sailfish guest passed package integrity and then rejected
Chrome with `INSTALL_FAILED_INSUFFICIENT_STORAGE`. Its framework.jar
SHA-256 is `580e70fea0a8c46ded0ce3f522645deab2bc7bec47f1e12a14cb9d36015ce873`.
The installed-size method adds the arm64 libraries despite the signed
manifest setting `extractNativeLibs=false`. This matches [Android 14
r25][old] and differs from [r29][new]. [InstallingSession][install]
checks space again after staging. With the source and staged copy on
tmpfs, 519,057,408 bytes were usable and 67,108,864 were reserved.
The check wanted 396,629,961 APK bytes plus 277,648,000 native bytes.
The read-only volume removes that duplicate storage burden.

[spec]: https://immersive-web.github.io/webxr-webgpu-binding/
[blink]: https://github.com/chromium/chromium/blob/b8b3d567f935b5119cf60ac377e3b9cfcc8bc657/third_party/blink/renderer/platform/runtime_enabled_features.json5#L8972-L8976
[feature]: https://github.com/chromium/chromium/blob/b8b3d567f935b5119cf60ac377e3b9cfcc8bc657/device/vr/public/cpp/features.cc#L18-L20
[mapping]: https://github.com/chromium/chromium/blob/b8b3d567f935b5119cf60ac377e3b9cfcc8bc657/content/child/runtime_features.cc#L218
[packing]: https://github.com/chromium/chromium/blob/b8b3d567f935b5119cf60ac377e3b9cfcc8bc657/third_party/blink/renderer/modules/xr/xr_gpu_binding.cc#L101-L153
[transport]: https://github.com/chromium/chromium/blob/b8b3d567f935b5119cf60ac377e3b9cfcc8bc657/device/vr/openxr/android/openxr_graphics_binding_open_gles.cc#L314-L374
[rev]: https://storage.googleapis.com/chromium-browser-snapshots/Android_Arm64/1779132/REVISIONS
[zip]: https://storage.googleapis.com/chromium-browser-snapshots/Android_Arm64/1779132/chrome-android.zip
[lab]: ../../platform/pacific/linux44/STAGE-FRAMEWORK.md
[host]: ../../platform/pacific/linux44/HOST-FRAMEWORK.md
[old]: https://github.com/aosp-mirror/platform_frameworks_base/blob/android-14.0.0_r25/core/java/com/android/internal/content/InstallLocationUtils.java#L444-L462
[new]: https://github.com/aosp-mirror/platform_frameworks_base/blob/android-14.0.0_r29/core/java/com/android/internal/content/InstallLocationUtils.java#L444-L462
[install]: https://github.com/aosp-mirror/platform_frameworks_base/blob/android-14.0.0_r25/services/core/java/com/android/server/pm/InstallingSession.java#L225-L269

## Separate browser capability from Android XR shell startup

For the seated diagnostic, use a read-only runtime manifest and leave
the Android XR device feature off. The [system profile](../../platform/pacific/android14/openxr/README.md)
documents an AndroidX XR startup dependency on anchor sharing. Keep the
companion profile separate. Verify Android can start an isolated renderer
under its own process group before interpreting JavaScript results.

Run the script first with its default flags. In a second, disposable run,
pass `openxr` as its only argument. This selects the OpenXR web provider,
enables the experimental WebGPU binding and requests adapter information
for diagnosis. Compare both traces and verify which runtime the browser
actually loaded. A forced provider result cannot establish default
browser support. The script never opts out of process isolation or GPU
driver policy. It removes its temporary command line after each launch.
See the [on-device comparison](ADRENO530.md) for the binding and
provider controls and the separate Graphite adapter policy.

## Check browser canvas and texture transfer

A successful compute dispatch says little about a texture the browser
can actually display. After each successful WGSL readback, configure a
128×64 WebGPU canvas using the browser's preferred format. Render a
green triangle over a red clear, clipped to the left half, then the
right. Check each half at the same two coordinates on both frames,
accounting for BGRA where applicable.

* `texture:true,true` means each frame's GPU texture copy matched after
  mapping the staging buffer.
* `2d:true,true` independently checks the browser's canvas-to-canvas
  transfer using `drawImage` and `getImageData`.
* `validation:clean` records the WebGPU validation scope.

These are deliberately small synchronized tests. They cannot measure
frame pacing, prove zero-copy composition, or verify immersive scanout.
The host tests include fabricated stale second frames in both channel
orders. Run `bash test.sh` before testing the debug APK.

On the Go, the OpenXR diagnostic returned Vulkan on the Adreno 530
for each request (default, compatibility, XR). All three WGSL results
matched. All six `rgba8unorm` frames matched by texture readback and
by 2D transfer. Each validation scope was clean. The page stopped at
`session:requires-user-gesture`.

In [Blink's pinned binding][wrapper] the WebGPU texture is an array of
eyes over a side-by-side RGBA8 swapchain. At the end of a frame, Blink
[copies the slices][slices] directly when formats match and uses a
render pass otherwise. The [Android transport][transport] shares a
hardware buffer with the OpenGL ES OpenXR binding. The small canvas
test stops short of that path. Even successful browser-side readbacks
leave the array transfer, native fences and per-eye submission to verify
in an attended session.

[wrapper]: https://github.com/chromium/chromium/blob/b8b3d567f935b5119cf60ac377e3b9cfcc8bc657/third_party/blink/renderer/modules/xr/xr_gpu_binding.cc#L121-L153
[slices]: https://github.com/chromium/chromium/blob/b8b3d567f935b5119cf60ac377e3b9cfcc8bc657/third_party/blink/renderer/modules/xr/xr_gpu_texture_array_swap_chain.cc#L53-L123

## Probe full-size WebGPU array copies

When the XR-compatible device is available, the page also clears two
1280×1440 RGBA8 array slices to opposite colors and copies each into
its half of a 2560×1440 canvas. On the next frame the colors reverse.
Check both centers on both frames using mapped GPU reads and 2D canvas
copies. This mirrors the matching-format slice packing above. The test
uses an ordinary canvas and cannot substitute for an XR compositor.

On the Go in run 227, the openxr diagnostic logged the ODM runtime,
a successful OpenXR instance and the non-fallback Vulkan adapter. The
record was `xr:packed:1280x1440x2:texture:true,true:2d:true,true:validation:clean`.
These are center samples. The test leaves per-pixel integrity, immutable
eye assignment during motion and actual immersive display unverified.
