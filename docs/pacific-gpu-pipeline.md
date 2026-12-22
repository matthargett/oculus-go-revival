# Chromium and native stereo on the Go

The native-size input benchmark sustained **27.29 fps**, below the 37 fps
goal. It delivered **70.32 presentations per second** in the 72 Hz mode.
The [Prism comparison](#prism-on-the-android-14-guest) exposed cross-eye
sampling at the panel, fixed with a per-eye sampling boundary.

The [direct image follow-up](pacific-direct-images.md) tests the WebGPU
feature gates and RGBA8 versus BGRA8, then measures the same Monado
swapchain with independent Vulkan and GLES producers. The matched
GPU clocks explain the presentation drop in the lightweight probe.

## What is fast enough?

The target is 37 new stereo scenes per second while the compositor
warps at 72 Hz. That gives the whole system 27.03 ms per scene and
13.89 ms per scan. The previous [40 fps observation](pacific-compatibility.md#where-the-40-fps-went)
used a different workload. Compare the same render size, geometry,
MSAA, queue depth and browser settings when judging a change.

These Android 14 tests used Linux 4.4.302 in RAM, the Pixel Vulkan
driver, ChromePublic 162, the Android OpenXR loader and Monado IPC on
a Go. A 72 Hz mode vote, 72 warp submissions and 72 distinct displayed
buffers are different measurements. The last two rates below come from
matching compositor jobs to SurfaceFlinger latency records. A repeated
source still counts as a presentation. Measurements cover matched
intervals only. No external camera or through-lens test was available.

## Browser gates

On boot 269, WebGL through ANGLE Vulkan returned correct red and green
multiview pixels. The native Vulkan device reports six views. Chrome's
[Android OpenXR binding](https://github.com/chromium/chromium/blob/b8b3d567f935b5119cf60ac377e3b9cfcc8bc657/device/vr/openxr/android/openxr_graphics_binding_open_gles.cc#L97-L137)
explicitly calls `gl::DisableANGLE()` before initializing native EGL.
It names Cardboard in a TODO. That message alone says nothing about
a failed capability test. The GPU process could use ANGLE for WebGL
while XR used native EGL. The isolated lab used DefaultANGLEVulkan,
SkipVulkanBlocklist and passthrough, without forcing the process-wide
GL implementation. These diagnostic flags provide no stock shipping
compatibility guarantee.

The [WebGPU probe](../browser/pacific/samples/MULTIVIEW.md) got exact
one-layer pixels at 1× and 4×, but Blink never read the view count,
WGSL disallowed view instancing and Dawn rejected both the two-layer
attachment and the multisampled array. An advertised Vulkan extension
cannot teach these browser APIs about an array. The [experimental
stack](../browser/pacific/view-instancing/README.md) prepares the Blink,
Dawn, Vulkan and sample changes, plus a separate [clear workaround](../browser/pacific/view-instancing/CLEARS.md).
The pinned source and generated-header checks passed. **All device
WebGPU results below use separate passes.** The modified browser has
not been built. Require red/green readback, the correct layer masks
and motion on both eyes across clears and reuse before enabling it.

## Follow the work before changing priorities

Boot 269 recorded 84 complete Chrome tokens in 4.211 seconds with
KGSL activity on the same clock. Tracing slowed the scored page to
21.92 fps. Use this run for ordering, not for ranking changes.

* Median and p95 Chrome XR fence waits were 0.179 and 0.386 ms.
  None of the 83 observed merged fences was pending at the queue event.
  Later Monado waits for the app's completed work are separate.
* The union of observed KGSL submit-to-retire spans covered 75.5% of the
  interval. There were about 1,027 ms with no submitted job, of which
  556 ms overlapped a WebGPU operation. This is a trace coverage
  estimate. KGSL intervals include preemption. Adding overlapping
  intervals across contexts would double-count work.
* In 68 common 2,520-byte Dawn decoder calls a small job preceded a
  much larger one. The median queue gap was 7.253 ms, with a conservative
  median thread CPU lower bound of 4.933 ms. The mean gap with no job
  submitted on any observed context was 4.243 ms. That gap can include
  work on the CPU and descheduling. The byte count identifies a recurring
  pattern, not an API. [Join method and tests](../browser/pacific/fences/DAWN-SUBMIT.md).

The [request-to-submit join](../browser/pacific/fences/DAWN-SUBMIT.md#is-the-app-waiting-to-request-its-next-frame)
also tests whether Chromium waits too long to request the next frame.
After startup, all 79 observed requests preceded the return from
`xrEndFrame` by a median of 16.966 ms. For 75, the trace includes a
delayed frame-data interval with a median of 16.634 ms. The next
`xrWaitFrame` entered a median 0.850 ms after the end call returned.
[Chrome can defer a pose while another is pending](https://github.com/chromium/chromium/blob/b8b3d567f935b5119cf60ac377e3b9cfcc8bc657/device/vr/openxr/openxr_render_loop.cc).
The events do not name a reason for each deferral.

Of 78 adjacent pairs, 53 began the next callback before the preceding
XR GPU batch retired. Only nine queued the large draw that early. Relative
to retirement, median callback entry was 7.028 ms early and median
queueing was 12.034 ms late. There is CPU and GPU overlap. Much of it
is spent before a large draw can begin. Extra application queue capacity
does not remove that handoff.

On boot 270 a disposable supervisor changed only the ordinary CFS
CrGpuMain thread in the Chrome privileged process. It required the
expected UID range, name, task identity, mask 15 and nice −8, checked
the resulting settings and restored them. The experiment set mask 12
(CPUs 2 and 3) and nice −12. The comparison uses ten-second schedstat
deltas in ms per second. CPU run time and runnable delay can overlap
between threads.

| Thread | 268 CPU | 268 waiting | 270 CPU | 270 waiting |
|---|---:|---:|---:|---:|
| CrGpuMain | 479.08 | 235.59 | 476.32 | 155.99 |
| CrRendererMain | 188.44 | 152.67 | 191.29 | 213.96 |
| OpenXR render loop | 122.03 | 151.30 | 122.47 | 164.11 |

The GPU thread waited 34% less. The renderer lost almost the same
amount of scheduling time. The improvement in throughput was below
1% in these single trials. Leave normal placement in place. An earlier
cold big-core run hit 593 allocation stalls and the weighted-only run
included extra GPU replays, so neither isolates a scheduling effect.

## Native-size input selection

Use the [pinned diagnostic controls](../browser/pacific/samples/GPU-PASSES.md).
Each view is 1280 × 1440. The original grid, ripple, render bundles,
4× MSAA and two outstanding completion tickets are held fixed unless
indicated. The benchmark camera deliberately uses the same view on
each side. Prism tests real stereo separately. The app column measures
the first load after warmup. Fresh and displayed use paired intervals
near the end of that load. All entries are per second.

| Run | Change | App | Fresh | Displayed | Matched s |
|---|---|---:|---:|---:|---:|
| 268 | Baseline | 26.24 | 26.31 | 70.52 | 10.00 |
| 269 | No completion bound | 26.40 | 26.51 | 70.72 | 10.00 |
| 270 | Big cores and nice −12 | 26.47 | 26.51 | 69.72 | 10.00 |
| 272 | Reuse transient targets, compact bindings and skip redundant writes | 28.89 | 28.91 | 71.12 | 10.00 |
| 272 | Original geometry path, MSAA off, exit timed out | 30.07 | 29.64 | 70.66 | 8.70 |

On the first cold attempt in 272, Blink hit a fatal assertion on a
missing destination shared image. The renderer stopped progressing.
The repeated target for 1.418 seconds includes the time needed to
report the crash. Exclude this window and the subsequent failed CDP
connections. A new navigation restored the renderer. The two rows for
272 are separate runs after recovery. The shorter second row ended near
the RAM deadline. A [pinned browser fix and test](../browser/pacific/missing-image/README.md)
handle the missing image and trace the layer ID. The exact cause of the
lookup miss remains open. The patched APK has not been tested.

## The stall near one minute

The [strip experiment](../browser/pacific/samples/GPU-PASSES.md#reduce-grid-index-bandwidth)
on boot 273 preserved triangle order, winding, ripple and 4× MSAA.
It cut the number of submitted indices per stereo pair from 1,236,816
to 435,536. The five complete windows ran at 27.10, 27.15, 26.17,
28.29 and 26.97 fps. The aggregate was 1,357 frames in 50.012 seconds.
The sixth stalled. This is a failed minute and offers no case for
enabling strips over ordinary indexed triangles.

Frame 1,586 began at guest time 239.595 s and was delivered at 271.690 s.
In between, Chrome polled OpenXR and Monado warped the same source.
The app had not released its image. The GPU thread ran just 2.36 ms per
second from t=242–263. The 1,572 submitted queue promises had all
resolved by teardown. The host observed the hidden document, brought
Chrome back to the foreground and cancelled the stalled benchmark.
One client API poll line was truncated. The frame record and compositor
history used here are separate.

Chrome's [hidden-page timer](../browser/pacific/foreground/README.md)
can freeze a silent page after a minute on Android. This is a good
match to the duration from immersive entry. A hidden document is
normal while the XR activity covers the tab, and the original run
did not listen for a freeze event. The new control records document
freeze and resume events separately from XR visibility, callback and
queue progress.

## A complete native-size minute

Boot 274 ran the same two-slot, original-geometry workload with compact
bindings and transient target reuse. Chrome logged the temporary
`--disable-features=stop-in-background` override. Document visibility
was hidden for 67.543 seconds. All 1,759 stereo callbacks returned and
all 1,759 completion promises resolved, with a peak of two outstanding.
There were no recorded freeze or resume events. Permissions were reset
after the session. The change from strips back to triangles and the
new lifecycle observer prevent isolating the flag as the sole cause.
Use the narrowly scoped source experiment for a browser build. Avoid
disabling the idle policy globally on a daily-use device.

The [minute harness](../browser/pacific/samples/GPU-PASSES.md) counted
**1,638 frames in 60.0223 s of XR time, 27.29 fps**. Wall time was
60.0362 s, or 27.28 fps. The 37 fps target failed in every interval.
The original page's 68.4 fps load criterion also failed.

| Interval | Frames | XR fps | Wall fps | p95 arrival gap, ms | Worst gap, ms |
|---|---:|---:|---:|---:|---:|
| 1 | 278 | 27.77 | 27.74 | 49.2 | 86.2 |
| 2 | 282 | 28.21 | 28.24 | 50.2 | 70.6 |
| 3 | 262 | 26.14 | 26.14 | 49.2 | 74.8 |
| 4 | 283 | 28.39 | 28.36 | 50.8 | 84.7 |
| 5 | 274 | 27.37 | 27.39 | 50.4 | 75.4 |
| 6 | 259 | 25.87 | 25.84 | 51.3 | 72.1 |

The matching compositor window covered t=196.957–256.957 seconds.
Monado recorded 4,308 warps, of which 4,286 had tracked poses. Median
warp GPU time was 3.779 ms. The display join covered 59.995 seconds
and counted 1,637 source changes and 4,219 successive presentation
pairs. That is **27.29 fresh scenes and 70.32 presentations per second**.
There were 96 missing scan periods, 88 unpresented warps and eight
skipped rendering slots. Those last two counters are independent.
Pose to presentation measured 21.471 ms median and 21.591 ms p95.
This measures timestamps, not physical photons. The worst interval
between presentations was 41.772 ms.

All 110 clock samples at t=197–257 s reported 652.8 MHz. The GPU
thread used 482 ms of CPU and spent 212 ms runnable per second.
The renderer used 174 ms and waited 145 ms. The OpenXR thread used
119 ms and waited 130 ms. This still leaves CPU contention, but
measuring runnable time alone overstates how much can be recovered by
changing affinity.

### Splitting work by eye

On the same boot the split control issued 776 submissions across 388
complete stereo callbacks. It used the same pose for both eyes and
one completion ticket for the pair. Against the first ten measured
seconds of the combined run, the median queue completion interval
fell from 51.9 to 45.1 ms. Median JS callback time increased from
2.2 to 2.8 ms and throughput fell from 27.77 to 27.23 fps. The display
join measured 27.15 fresh pairs and 69.85 presentations per second
over 9.649 s. Keep the single submission for this workload. This is
a short comparison, not a second full minute.

## Which work costs the most?

On boot 270, 32 of 32 timestamp-query samples were valid at the observed
652.8 MHz. This diagnostic adds a no-resolve replay every eighth frame,
so exclude its throughput from the table. The left and right passes
are consecutive within one command encoder.

| GPU interval | Median ms | p95 ms |
|---|---:|---:|
| Ripple compute, 793 workgroups | 0.432 | 0.492 |
| Left draw and resolve | 12.376 | 18.406 |
| Right draw and resolve | 12.460 | 14.776 |
| Both eyes | 24.836 | 33.095 |
| Compute start to right end | 25.304 | 33.567 |
| Right replay without resolve | 11.902 | 14.131 |
| Paired right delta | 0.619 | 4.167 |

The right-eye delta includes cache order and preemption effects. It
cannot isolate a post-pass copy. [Dawn's Qualcomm workaround](https://dawn.googlesource.com/dawn/+/08ce7086e35ffafb3058289d36752e6a2882fb54/src/dawn/native/RenderPassWorkaroundsHelper.cpp#121)
can use a temporary resolve to avoid targeting a nonzero layer.
GPU timestamps may include timewarp. Do not add warp to these spans.

A second way to budget uses mutually exclusive GPU work reconstructed
from the paired trace. After trimming the first 700 ms, 251 warps cost
3.525 ms each on average. At 72 Hz that reserves 253.8 ms every second,
leaving 20.17 ms per new 37 fps scene. The observed recurring jobs total
22.62 ms after subtracting nested work, implying 32.98 fps at zero idle
time for this mix. The [budget calculation](../browser/pacific/fences/DAWN-SUBMIT.md)
is sensitive to tracing, assignment of jobs and startup. It neither
proves a hardware limit nor predicts how a new shader would perform.

There are two promising places to recover the extra 2.46 ms.

1. [Blink packs the XR array into an atlas](https://github.com/chromium/chromium/blob/b8b3d567f935b5119cf60ac377e3b9cfcc8bc657/third_party/blink/renderer/modules/xr/xr_gpu_texture_array_swap_chain.cc#L53-L123)
   using two texture copies when formats match. This is a candidate
   for the 3.274 ms extra Dawn job.
2. [Chromium's GLES binding](https://github.com/chromium/chromium/blob/b8b3d567f935b5119cf60ac377e3b9cfcc8bc657/device/vr/openxr/android/openxr_graphics_binding_open_gles.cc)
   draws the atlas into the OpenXR target. This is a candidate for the
   3.748 ms XR job. Each whole-atlas read and write accounts for
   28.125 MiB of logical traffic, roughly 1.02 GiB/s at 37 fps.

Confirm the job identities with markers before attributing the times.
For a single opaque layer, try exposing the acquired and waited
runtime allocation as the shared image. Keep projection flip metadata,
color encoding, dimensions and protection unchanged. Respect both
acquire and release fences, and retain the existing composition path
for overlays and transforms. Even if that removes the whole 3.748 ms
job, the model allows just 1.29 ms of idle time per frame at 37 fps.

## Prism on the Android 14 guest

[Native Prism](../openxr/scene/ipc/README.md) uses a new Vulkan recording
each frame with view mask 3. [Browser Prism](../browser/pacific/samples/PRISM.md)
uses the original WGSL on WebXR and Dawn. Both resolve to 1280 × 1440
per eye. Except where indicated these are short boot 271 runs on the same device, with real
stereo poses and the same out-of-process compositor. Lower inner shading
changes image quality. The browser and native implementations also
differ in the number of draws and transport work.

| Client and inner shading | App fps | Fresh/s | Displayed/s |
|---|---:|---:|---:|
| Native 1280 × 1440 | 11.99 | 11.99 | 24.65 |
| Native 768 × 864 | 27.34 | 27.29 | 54.68 |
| Browser 1280 × 1440 with panel capture | 7.93 | 8.05 | 26.15 |
| Browser 768 × 864 | 17.98 | 17.98 | 35.96 |
| Browser 1280 × 1440 with fixed boundary and capture, boot 274 | 8.52 | 8.60 | 23.91 |

The full-shading browser trial includes a 516 ms outlier during panel
capture. In the same interval the guest migrated 4,158 pages, swapped
out 459 and incurred 111 major faults. Avoid treating that rate as
a clean timing. The native full-shading median app fence was 82.61 ms.
A complete warp fit inside 119 of 120 measured app waits. The app therefore did
not hold the GPU for that entire wait. It does not guarantee the next warp can start on time.

Native rows at frames 7, 14 and 20 had 847, 449 and 758 differing
positions. Browser readback separately confirmed disparity and motion.
The calibrated panel check then caught a boundary defect missed by
those rows. Native separate textures lit zero of 1,949 sampled points
beyond the inner edges, but the packed image lit all 1,949. A warped
sample outside one rectangle could land inside the other eye.


The [Monado patch](../platform/pacific/monado/service/SUBIMAGE.md)
clamps each distorted color tap to its own rectangle and applies the
corresponding black border weight. The boot 274 panel had **zero of
1,949** inner probes lit. All 19,244 center probes remained lit, and
all 6,593 outer or vertical probes remained black. The full browser
motion and disparity checks had passed in boot 273 with this service.
The boot 274 browser warp GPU median was 3.673 ms versus 3.405 before
the fix. The two captures had different memory pressure. Compare a
specialized packed-image shader to an unchanged native shader before
drawing conclusions about overhead.

In boots 269–274 the CPU set remained 0–3 and sampled battery current
limiter masks remained zero. The hottest reported on-chip sensor
sample was 81.0 °C at the end of boot 274. The lab left the normal
frequency governors and protection mechanisms active. This is not
a long-term wearable thermal test. Both boot partition digests were
checked around each RAM boot.

## Reproduction and review order

* Start with the [capability check](../browser/pacific/samples/MULTIVIEW.md),
  the [pinned driver inventory](../platform/pacific/graphics/results/go-android14.json)
  and the [guest automation](../browser/pacific/samples/AUTOMATION.md).
  Use the full archive for media. The reduced archive is only for the benchmark
  and Prism fixture.
* Compare the benchmark on the same geometry at 1280 × 1440 per eye with
  4× MSAA, ripple, bundles and a two-ticket limit. Leave profiling off in
  timed runs. Capture GPU intervals and trace events in separate trials.
  Use [the minute comparison](../platform/pacific/monado/service/WEBGPU-MINUTE.md)
  to separate the page clock from observed presentation.
* Review the Blink lifetime, missing-image and view-instancing patches
  independently against the pinned source. Verify the clean input hashes
  before composing them. The application and headset routes used here
  do not require patching private driver code or writing boot slots.

The report contains no private firmware, camera data, browser trace,
controller identifier, calibration or boot image. Host tests cover the harness and checked
source transformations. They do not establish OpenXR or WebGPU conformance.
