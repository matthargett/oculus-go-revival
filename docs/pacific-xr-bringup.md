# Pacific OpenXR, Monado and browser trials

These are temporary Linux 4.4.302 and Android 14 runs on one Oculus Go.
Stock Android 7.1.1 remains the boot target. The guest uses the Go's
optical calibration, a host-backed read-only root and a disposable data
partition. The browser and radio tests do not require Google Play services.

The browser tests here use the in-process runtime. See the
[separate Monado service, public sensors and GPU fence measurements](pacific-monado-service.md)
for the follow-up on this hardware. The service retains the Go's
calibrated optics, sensor path and 3DoF tracking policy. Do not distribute this permissive lab
guest or promise compatibility with arbitrary Android XR applications.

## Premature synchronization

The generated runtime queued SYNCHRONIZED, VISIBLE and FOCUSED while
processing xrBeginSession. A running session is still READY at that
point. The fix publishes the first successful xrEndFrame with release
and acquire ordering. A zero-layer frame counts. The poll path advances
the session, checks surface availability and grants focus only when the
Android window actually has it. Surface loss has a separate shutdown path.

With the runtime conformance layer active, the same six space cases
previously logged 12 early transitions on Vulkan2 and 12 on GLES. Each
binding then passed 450 assertions with zero such warnings. Tests used
Khronos CTS 1.1.65.0 in a guest without CTS access to live motion. The unmodified
hello_xr GLES and Vulkan clients still submitted frames on run 228.

## Which Monado components fit

These early observations predate the new service and sensor HAL.
The [component trials](../platform/pacific/monado/README.md) used
Monado revision `1f117617d2589fe9d6e163f94cca8df5a3df3edd`.

* The Android SensorManager exposed neither the gyroscope nor the
  accelerometer. The stock Cardboard driver cannot use the private
  BMI055 feed. The Go adapter exercised actual xrt_device callbacks.
  Across 16,900 UV queries the largest tangent error was 2.384e-7.
  Of 96 live requests, 95 tracked and advanced. The oldest tracked
  sample was 16.173 ms. One untracked request remains unexplained.
  A deliberate 35 ms gap held the pose with tracking cleared, and
  live tracking resumed. Keep position tracking off on the Go.
* On two boots the projection and quad shaders matched all 32,768
  expected pixels per run. Each run used four 128 × 64 renders with
  16 and 32 ordered draws, both forward and reverse, from one atlas.
  These were offscreen graphics tests. They did not exercise service
  discovery, simultaneous swapchains or timewarp.
* The device has 16 per-stage samplers. The upstream compute layout
  asks for 128 combined samplers and is also created during graphics
  setup. A smaller layout passed host arithmetic checks only. Start
  with the graphics compositor and verify descriptor writes, the
  service connection and imported images on the Go before switching
  clients. Reuse the vendor-independent application boundary for Quest.

## Native layer checks

Use the [ordered layer test](../openxr/prism14/ORDERED.md) with the
Android loader. The GLES and Vulkan2 clients each rejected 17 layers,
then presented 16 ordered layers with two 1280 × 1440 eyes. The first
scene selected slices of array images. The second included cylinder,
equirect2 and cube layers alongside projection and quads. Calibrated
captures of each scene passed 78 probes per binding. The maximum channel
error was 3/255 on GLES and 2/255 on Vulkan2. Coverage includes eye masks,
alpha and order, two curved tiles and one cube orientation. These checks
do not cover every UV, angular range, format or depth image.

In run 231 the selected Vulkan2 groups passed 8 core, 5 session, 6 space
and 5 property cases, 24 total. GLES space tests passed 6/6. The tests
also revealed 13 lines about invalid enum values across the Vulkan2
space and property and GLES space groups. Returning validation errors
for unknown values removed eleven. Checking whether the instance version
or an enabled extension actually defined the view type removed the last
two in run 234. That run passed 8 + 6 + 5 Vulkan2 and 6 GLES cases.
This is a subset of OpenXR CTS.

## Browser startup and layer creation

1. In a fresh offline profile, grant VR to the fixture's loopback origin
   via [DevTools](../browser/pacific/samples/AUTOMATION.md) and activate
   the page's own control. No persistent permission or AR grant is needed.
2. A configless Chromium EGL context returned no usable config ID. A
   sharing check selected config 9 from 12 candidates.
3. ChromePublic 162 packed a 3840 × 2160 projection using the per-view
   limit. The runtime allowed only 2560 pixels across. In run 231,
   xrCreateSwapchain failed with -8 twenty times. A 1280-pixel per-view
   maximum yielded a native 2560 × 1440 pair on run 232. The simple
   WebGPU diagnostic completed 30 stereo submissions.
4. The official equirectangular page then requested 4096 × 2048. Returning
   -8 tripped Chromium's CHECK in openxr_graphics_binding.cc at line 640.
   The ordered renderer now supports this wider single-slice landscape
   image. Run 234 logged successful allocation, a projection and equirect2
   in the same xrEndFrame, and 20 stereo callbacks. The same browser
   submitted projection with cube, cylinder, two quads, and quad plus
   cylinder in different sessions.
5. A focused Android tap produced the right simple controller's select
   down and up and one selectstart, select and selectend on each of the
   two input-selection pages and quad-select. This is a test-only action
   with no physical pose source. It does not establish an object hit or
   controller motion latency. The benchmark disables interactive listeners.

## WebXR results and controls

The [50-page matrix](pacific-webxr-results.md) lists individual observations.
The fixture excludes AR. Of 50 pages, 41 reported at least one pose with
left and right views and eight exposed two or more render-state layers.
Only 33 had ordinary stereo callbacks without a more specific outcome.
Three more received select. A failed benchmark, thrown callbacks and an
incomplete destroy test also reported stereo poses. The runtime was the
in-process Pacific build, with special browser flags and no permission
for the Chrome process to use the private IMU service. Page observations
are not headset tracking, comfort or compositor conformance results.

### Layer failures

* A cylinder frame arrived before image load. One of 17 callbacks threw.
  A guarded update completed 21/21. Checking OVR_multiview2 as well as
  OCULUS_multiview still left the multiview example disabled. Neither
  WebGL extension was exposed in this configuration.
* The stereo video page omitted the [required eye](https://www.w3.org/TR/webxrlayers-1/#dom-xrwebglbinding-getsubimage).
  It completed 0/60 callbacks. Supplying an eye reached a second error
  in 209/209 callbacks. The menu read button 4 from a one-button source.
  These tests used the labelled VP8 Bunny substitute in place of the
  original large Sloths video.
* Both official media-layer pages rejected the Everest stream with
  DEMUXER_ERROR_NO_SUPPORTED_STREAMS. With a 960 × 1080 top-bottom VP8
  Bunny video, each completed 19 callbacks. The runtime received a
  projection and two equirect2 layers per session. These pages do not
  query viewer poses, so a stereo callback count of zero is expected.
* The four WebGPU shape pages called constructors absent from this
  [XRGPUBinding interface](https://github.com/chromium/chromium/blob/b8b3d567f935b5119cf60ac377e3b9cfcc8bc657/third_party/blink/renderer/modules/xr/xr_gpu_binding.idl#L12-L29).
  A separate adapter drew all four into one projection. Each completed
  at least 15 stereo callbacks and passed its redraw and validation
  checks. Native WebGPU layer support still requires browser work.
* The WebGL layer lifetime test passed 4/8 checks. Blink's
  [destroy method](https://github.com/chromium/chromium/blob/b8b3d567f935b5119cf60ac377e3b9cfcc8bc657/third_party/blink/renderer/modules/xr/xr_composition_layer.cc#L62-L64)
  is a stub. The separate lifecycle control reached 7/8. JavaScript
  could not invalidate an already returned texture. Fix the native
  texture and swapchain lifetime before claiming support.

### Corrected pages and other controls

The [five focused sample changes](https://github.com/matthargett/webxr-samples/pull/6)
are separate from the default observations. Run 238 verified the corrected
video document and menu module against their digests. All 18 stereo
callbacks returned and the browser counted 15 texture uploads and 49
decoded frames with zero reported drops. Playback advanced 1.69 seconds
in a 4.86-second observation including startup. No original-stream or
through-lens video result follows from this.

* Separate media-layer repeats decoded 94 and 95 frames on WebGL and
  WebGPU respectively. Each reported zero drops over about three
  seconds of playback. They returned from 40 and 56 callbacks.
* The stereo projection adapter passed the quad and cylinder redraw
  checks with 16 and 18 callbacks. The cube session hit the lab deadline
  before a callback. The stereo equirect control did not start.
* The space-warp page rejected its required features. Deselecting
  space warp allowed 306 stereo callbacks but the four-shape benchmark
  still failed at 68.4 fps. Rotational timewarp does not implement the
  requested space-warp API.
* The inline stereo page automatically requested a privileged session
  without user activation. Activated requests for inline-stereo and
  local individually returned NotSupportedError. An activated viewer
  session was admitted but produced no callback in that control window.
* The positional audio demo returned all 22 stereo callbacks but a
  dependency used a dynamically compiled no-op, blocked by the fixture's
  content security policy. A separate control removed this operation
  and invoked the page's play function on entry. It retained the policy,
  returned all 126 callbacks and started three decoded sources at 48 kHz.
  The measured digital peaks were 0.233, 0.345 and 0.255. The reported
  output latency was 104 ms. No speaker output or acoustic latency was
  measured.

### Large scene and startup pressure

Run 233 lost the sample server, renderer and GPU process to the kernel
low-memory killer. Run 237 started Sponza alone with a 51,264,177-byte
[fixture](../browser/pacific/samples/sponza.py), fewer staged packages
and 512 MiB of zram swap. The 109 entries included all 69 original
scene images. The peak observed swap use was 194,220 KiB. Sampled
MemAvailable fell to 229,148 KiB. Background tasks still died.

The first click timed out during loading. After reattaching to the
same page and activating its own button, the immersive session completed
19 stereo callbacks in 8.619 seconds with no reported HTTP errors.
This is a startup window with a long stall. The resource observer
counted 69 image requests before entry and 134 by the last observation.
Investigate repeated renderer initialization before increasing the
swap budget. The run changed several variables and cannot isolate the
benefit of zram or the smaller archive.

### Renderer reuse on Sponza

[Reusing a compatible renderer](https://github.com/matthargett/webxr-samples/pull/5)
avoids calling setRenderer when a new XR layer can use the same
context and view mode. On the host, inline then immersive entry
reproduced three renderer creations, 207 image assignments and 309
primitive creations. The patch reduced those counts to one, 69 and
103. These are attempts in a fixture with mocked image and GL operations.

Run 240 used the same runtime, server APK, reduced ZIP and zram settings
as run 237. The isolated browser verified the replacement script digest.
All 69 images loaded but the inline session produced no callbacks during
a 75-second wait. Reattaching to the same document and activating its
button produced a first stereo pose in 4.24 seconds. Only then did the
inline callback counter advance. The reason for the preview stall is
unresolved.

| Measurement | Original, 237 | Reuse, 240 |
|---|---:|---:|
| Image resource entries by the last observation | 134 | 69 |
| glTF and binary resource entries | 6 | 2 |
| Lowest sampled MemAvailable, KiB | 229,148 | 775,184 |
| Peak observed zram use, KiB | 194,220 | 37,024 |
| Unique kernel kill log lines in sampled output | 14 | 0 |
| Completed stereo callbacks / elapsed seconds | 19 / 8.619 | 268 / 14.132 |

These are two startup trials with different activation times. Resource
entries do not establish upload counts. The partial runtime history
from 240 has 772 consecutive IDs, 759 positive present timestamps and
263 distinct stereo pairs in 13.181 seconds. This gives 57.51 presents
and 19.88 fresh pairs per second. Multiview was disabled. The sample's
session teardown timed out when the guard returned the Go to stock
after CPUs 2 and 3 went offline. The [power follow-up](pacific-monado-service.md#cpu-hotplug)
checks the mitigation mask and frequency limit.
Retest inline startup and session exit before merging this change.

## Input-selection benchmark

The [official WebGPU page](https://github.com/immersive-web/webxr-samples/blob/6d548461574f733e2d0578deb32b6f0387735dab/webgpu/input-selection-benchmark.html#L1058-L1136)
measures rendering throughput with selection listeners disabled.
It used 90 Hz as a fallback until Blink exposed the measured mode
through WebXRFrameRate. With the 72 Hz mode, the required rate was
68.4 fps. Every completed run failed at the first load of two shapes.

[Run the controls](../browser/pacific/samples/BENCHMARK.md) using the
sample's own checkboxes. Run 239 enabled direct single-projection
sampling, a producer slot per scan and 512 MiB of zram. Chrome used the
GLES OpenXR binding. The page column covers only the first 10-second
measurement after five seconds of warmup. The separate presentation
columns cover the longer runtime history, including startup and warmup.
Each row is one trial in the order shown. These are software timestamps.

| MSAA | Ripple | Page frames / seconds | Page fps | Present records / new pairs | Runtime seconds | Presents / new pairs per second | Warp sample to present p95 (ms) |
|---|---|---:|---:|---:|---:|---:|---:|
| 4× | Off | 314 / 10.008 | 31.38 | 931 / 449 | 15.447 | 60.21 / 29.00 | 60.31 |
| Off | Off | 334 / 10.011 | 33.36 | 1,014 / 486 | 14.877 | 68.09 / 32.60 | 45.03 |
| 4× | On | 336 / 10.026 | 33.51 | 564 / 310 | 15.322 | 36.74 / 20.17 | 225.61 |
| Off | On | 314 / 10.022 | 31.33 | 908 / 447 | 14.794 | 61.31 / 30.15 | 57.08 |

The default settings gave the highest callback rate and worst display
delivery. From seconds 5 to 10 the display history contained 9.98
presents and 9.58 new pairs per second. Of 564 positive timestamps, 67
had a sample-to-ready interval over 100 ms. Its p95 was 207.32 ms.
The ready-to-latch and latch-to-present p95 values were 25.85 and
12.41 ms. None of those latter intervals exceeded 100 ms. Across the
four trials latch-to-present p95 varied by less than 0.02 ms.

The long delay came before the buffer was ready. During the worst
interval sampled swap-in and swap-out counters were flat, but CPU
frequencies varied and the device was warm. Earlier runs of the same
default build also varied. Run 236 recorded just 25.02 new pairs per
second. A separate run 238 without MSAA recorded 32.37 page fps and
31.50 new pairs per second. Two follow-up attempts could not set the
controls and a third inherited a disabled button without requesting
a session. Run 239 navigated away before each repeat and verified all
four actual checkbox states.

Do not infer a specific GPU stall or a thermal cause from this sequence.
Capture Chromium WebGPU queue completion and the compositor's acquire
and warp fences on the same clock, then counterbalance run order at
matched temperatures. A sub-34 fps page rate even without either effect
also warrants tracing browser scheduling against xrWaitFrame. Reducing
the benchmark target would hide this limitation.

## Radio discovery

The [passive scanner](../platform/pacific/linux44/radio/README.md) ran
on the 4.4 kernel before Android started in its private network namespace.
On run 232 the signed WLAN module saw 100 fresh BSS entries, 42 in
2.4 GHz and 58 in 5 GHz. Eleven matched the requested network name
byte for byte after correcting capitalization. An eight-second BLE
scan produced 163 advertisements from 53 distinct typed addresses.
Addresses can rotate. No association or pairing was attempted. Both
scan paths returned zero. The supervisor's extra errors field prints
errno after a successful waitpid and is stale. It is not an error count.
Android framework radio support remains unverified.

## Validation boundary

Runs 228 through 240 were temporary boots. Both boot partition hashes
matched before and after all 13 runs, including the early browser
and transport failures. The last stock check returned Android 7.1.1
on slot B with a regular shell UID. Nothing in this series enables
a permanent browser grant or installs the lab guest as an OS update.

The integrated host run passed 164 Python and 57 Node tests, including
negative cases for response substitution and navigation. Java checks
covered the HTTP server and activity lifecycle. The five sample files
matched the digests of the controlled changes. The host checks use
fixtures. No full OpenXR CTS, browser conformance or production
security claim follows from them.

In run 240 the last permission reset and forward-removal calls could
not complete after the guest exited. Its browser profile was disposable.
On stock Android the host found no ADB forwards, no temporary Chrome
command line and all four CPU cores online.
