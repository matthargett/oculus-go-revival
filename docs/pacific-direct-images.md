# Shared stereo images on the Android 14 Go

See [WebGPU pass costs and native scan misses](pacific-frame-budget.md) for the follow-up on the 37 fps target and the 40 missed scans.

See the [two-minute comparison of GPU deadline feedback](pacific-warp-deadlines.md) for measured display rates, clocks and thermals.

The [Monado experiment](../platform/pacific/monado/service/DIRECT-AHB.md)
exposes the actual waited GLES swapchain image. The Chromium 162 APK
installed in the RAM guest still uses its ordinary intermediate image.
Keep those results separate when estimating performance.

## Color and bandwidth

[XRGPUBinding][format] accepts RGBA8 and BGRA8. Chromium prefers RGBA8
and uses RGBA8 for the underlying mailbox. In [Blink's packing step][pack],
matching formats use two texture copies. A different format needs a
conversion draw. The GLES OpenXR target used here has sRGB interpretation
and a single-layer RGBA8 Android allocation. Storage size alone cannot
establish the color transfer function, orientation or alpha treatment.

| Requested format | Frames in scoring window | App fps | Presented Hz | New displayed pairs/s |
|---|---:|---:|---:|---:|
| RGBA8 | 281 | 28.07 | 70.25 | 28.17 |
| BGRA8 | 240 | 23.91 | 66.47 | 23.90 |

These were consecutive short runs on boot 276 with the same original
input-selection mesh, ripple, render bundles, 4× MSAA, compact bindings,
reused targets and two outstanding tickets. Both scored approximately
ten seconds and exited XR. The SurfaceFlinger joins covered 8.98 and
8.62 seconds respectively. BGRA8 ran second, so heat and run order
remain confounders. Keep RGBA8 as the default.

A 2560×1440 atlas occupies 14.0625 MiB at four bytes per pixel.
Eliminating one full read and write would save 28.125 MiB of logical
traffic per pair, about 1.02 GiB/s at 37 fps. Physical traffic depends
on tiling, compression and caching. The [browser change](../browser/pacific/monado-ahb/README.md)
targets the last [GLES redraw][gles]. The earlier Blink packing step
and the MSAA resolve remain.

Use the ordinary benchmark options and set `PACIFIC_GPU_PASS=combined`
or `PACIFIC_GPU_PASS=bgra-combined`. The latter checks both transformed
input hashes and the actual WebXR color format.

[format]: https://github.com/chromium/chromium/blob/b8b3d567f935b5119cf60ac377e3b9cfcc8bc657/third_party/blink/renderer/modules/xr/xr_gpu_binding.cc#L260-L275
[pack]: https://github.com/chromium/chromium/blob/b8b3d567f935b5119cf60ac377e3b9cfcc8bc657/third_party/blink/renderer/modules/xr/xr_gpu_texture_array_swap_chain.cc#L53-L123
[gles]: https://github.com/chromium/chromium/blob/b8b3d567f935b5119cf60ac377e3b9cfcc8bc657/device/vr/openxr/android/openxr_graphics_binding_open_gles.cc#L292-L379

## Which feature gates matter?

The Go ran ChromePublic 162 from the same APK on both boots. The
trusted loopback guest requested OpenXR, WebXRWebGPUBinding, WebXRLayers,
ANGLE Vulkan, the blocklist override and WebGPU developer features.
Boot 277 added the unsafe WebGPU switch as an isolated diagnostic. It
exposed `chromium-experimental-timestamp-query-inside-passes` and the
`fragment_depth` language feature. Neither supplies native multiview.

| Check | 276 developer features | 277 developer and unsafe features |
|---|---|---|
| Secure context, WebXR, projection and subimage methods | Pass | Pass |
| WebGL multiview readback via ANGLE Vulkan | Red left, green right | Red left, green right |
| WebGPU one-view 1× and 4× color | Pass | Pass |
| WebGPU view features and maxViewInstanceCount | Absent | Absent |
| WGSL view_instancing | Disallowed | Disallowed |
| WebGPU two-view 1× | Attachment rejected | Attachment rejected |
| WebGPU two-view 4× | Array texture rejected | Array texture rejected |

The adapter request read the XR option. The WebGPU pass did not read
the view-count getter. A browser needs the XR binding **and** a WebGPU
implementation carrying the descriptors, device feature, limits and
shader support through to the GPU. See the [pinned multiview patch](../browser/pacific/view-instancing/README.md).
The installed APK performed two eye passes. Never use these results as
native WebGPU multiview timings.

## Cold startup and sustained rendering

Boots 272, 275 and 276 hit Blink's missing-image assertion. The
[batch trace](../platform/pacific/monado/service/OVERLAY.md)
shows two waits and one release in the second batch after creating
the projection. The balance stayed positive until the renderer abort.
Four successful warm retries skipped that transition.

The [startup control](../browser/pacific/samples/XR-PRIME.md) allows two
native callbacks to pass before the first subimage request. On boot 277
the same imbalance resolved at batch 68. All 1,710 stereo callbacks
finished and the session exited. A second cold start on 278 with developer features only balanced at
batch 59. It scored 265 frames at 26.44 fps in a short window and
exited cleanly. The log lacks mailbox IDs. Retain
the [Blink guard](../browser/pacific/missing-image/README.md) in the
source build.

The scored 60.0225 s included 1,611 new stereo frames at **26.84 fps**.
The six ten-second windows averaged 26.16, 27.55, 26.51, 27.49, 27.37
and 25.97 fps. The p95 callback gap was 53 ms with a worst gap of
270.2 ms. The display join covered 59.4663 s at **69.97 presentations/s**
and 26.82 new pairs/s. It found 116 missing scan periods, 104
unpresented warps and 12 skipped slots. The median warp cost 3.737 ms.
This misses the 37 fps target by 10.16 fps and requires roughly 27.5%
less time per completed frame at the same workload.

## Direct image transport

The [arm64 client](../openxr/direct-ahb/README.md) uses the Khronos
loader, a GLES session and Monado IPC. It writes the actual waited
swapchain allocation from a separate GLES context or from Vulkan,
then checks it through the original GL texture. For Vulkan the
ownership handoff uses FOREIGN and GENERAL at the boundaries with
explicit sync_fd transfers. The driver reported format 37
(R8G8B8A8_UNORM), 16,220,160 bytes per imported allocation and usage
0x300. Both the sampled and color-attachment usage bits were present.

The 276 GLES test verified 312 frames with 624 fence transfers.
The 277 Vulkan test verified 323 with 646. A second Vulkan check on
278 verified 337 frames with 674 transfers. All three runs cycled all three slots,
changed marker phase on every slot and rejected six invalid uses.
Separate compositor captures passed all 54 eye and marker probes on
each boot. Endpoint colors and binary markers test identification,
orientation and freshness. A grayscale ramp is still needed to measure
the color transfer function.

## How many of those images reached the display?

The [cadence check](../openxr/direct-ahb/CADENCE.md) compares each
ten-second client interval with paired SurfaceFlinger records. It
rejects an asserted clock match when samples are missing for more than
a second, a limit is active or any reading disagrees. Columns show
the median time in milliseconds for warp and pose to presentation.

| Boot and producer | Sampled MHz | App fps | Present/s | Fresh/s | Warp ms | Pose ms | Joined s |
|---|---:|---:|---:|---:|---:|---:|---:|
| 276 GLES | 214, 315 | 69.66 | 71.21 | 68.96 | 5.571 | 21.530 | 9.79 |
| 277 Vulkan | 133 | 65.90 | 36.12 | 36.12 | 12.649 | 35.404 | 9.30 |
| 278 Vulkan | 133 | 64.83 | 36.33 | 36.33 | 12.646 | 35.411 | 9.52 |
| 278 GLES | 315 | 69.93 | 71.58 | 69.64 | 5.551 | 21.522 | 8.75 |
| 278 Vulkan repeat | 133 | 64.62 | 36.50 | 36.50 | 12.652 | 35.396 | 9.29 |
| 279 Vulkan | 315 | 70.22 | 71.48 | 69.70 | 5.590 | 21.521 | 9.01 |
| 279 GLES | 315 | 70.37 | 71.42 | 70.11 | 5.560 | 21.522 | 9.91 |
| 279 Vulkan repeat | 133 | 63.51 | 36.28 | 36.28 | 12.651 | 35.406 | 9.45 |

The first 315 MHz request on boot 278 was active only from guest
time 140.03 to 142.93 s. Readback confirms that the original minimum
returned before any timed window. The first worker did not log the
specific exit reason. The following Vulkan → GLES → Vulkan sequence
ran under normal scaling. Every sampled Vulkan clock was 133 MHz
and every GLES clock was 315 MHz. The Vulkan passes skipped 339 and
329 warp slots. All measured Vulkan slots were reusable without
waiting on their resource fences.

The guest reported `msm-adreno-tz` as its active GPU governor. In
the Linux 4.4 tree, `drivers/devfreq/governor_msm_adreno_tz.c` ignores
submission notifications, updates on retire or idle and accumulates
at least 5 ms total and 1 ms busy before the normal firmware decision.
The update does not include a scanout deadline. A light producer that
misses warp slots can consequently look less busy. The logs do not
expose the firmware's decision rule.

On 279 the revised [trial worker](../platform/pacific/linux44/BATTERY-LIMITS.md)
waited for the first Monado surface, then requested a 315 MHz minimum
at t=143.294 s. It restored the previous level (5 → 7) on the stop
marker at 159.253 s. The 60 worker samples showed no cap change and
a maximum TSENS reading of 74.6 °C. No clock ceiling was raised.
Each scored run had 18 separate host frequency samples.

The two producers differed by only 0.06 presentations/s at the
same sampled clock. The Vulkan run skipped one warp slot. Releasing
the floor and repeating Vulkan brought back 337 skipped slots.
Median wait on the app fence rose from 0.042 to 2.796 ms while
median producer CPU time between swapchain wait and release fell
from 1.272 to 1.193 ms. These measurements support investigating
a deadline-aware minimum **while warping lightweight content**.
Leave the production scaling policy unchanged until longer power and
thermal comparisons are available.

This does not account for the heavy input benchmark. Of 110 GPU
clock samples in the browser minute, 109 were at 652.8 MHz and
one at 624 MHz. A higher minimum has little opportunity to help.
The gap to 37 fps is about 10.23 ms per pair in wall time. Even
if eliminating the GLES redraw removed all of the [previous 3.748 ms job](pacific-gpu-pipeline.md#which-work-costs-the-most),
that observation alone would not close the gap. The jobs overlap,
and the contribution of that redraw still needs a tagged A/B trace.

## Browser validation still needed

Use the [consumer](../browser/pacific/monado-ahb/README.md) and
[layout changes](../browser/pacific/monado-ahb-layout/README.md)
together. The layout patch changes the Dawn native ABI. Both must
be built with matching generated headers. Keep the switch off for
untrusted workloads. Add the [missing-image guard](../browser/pacific/missing-image/README.md)
and test the [multiview source changes](../browser/pacific/view-instancing/README.md)
separately so the two effects can be measured independently.

The patches passed host checks on pinned sources, including generated
Dawn types, extracted arm64 code, mocked Vulkan barriers, ownership,
fence sequencing, stale callbacks and overlay retirement. No rebuilt
APK was used. Require a trace showing the exact imported slot and
a completed direct submission for each displayed image. Test context
loss, failure to import and late overlay activation before considering
a broader rollout. Compare at least a full scored minute with identical
resolution, mesh, ripple, MSAA and queue depth. Verify the per-eye
pixels independently of the timing trial.
