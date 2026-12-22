# Monado, Android sensors and browser timing on Pacific

For subsequent browser tests using the separate service, see
[ChromePublic 162 with Monado on the Go](pacific-chromium-ipc.md).

All measurements here use a single unattended Go running temporary
Android 14 userspace on Linux 4.4.302. The guest uses disposable data
and a read-only host root. The production requirements for trusted
installation, service access, app switching, input and power management
remain open. There is no Google Android XR shell in this experiment.

## Separate compositor

Follow the [service instructions](../platform/pacific/monado/service/README.md).
The arm64 loader reads the ODM runtime manifest. Each application loads
the IPC client. A separate Monado process owns the graphics compositor,
SurfaceView, lens mesh and Go orientation driver. The client and server
exchange Android hardware buffers. Two startup failures needed different
fixes.

* On run 242 Android hid the installed service from the client. A
  queryable installation in the disposable guest and a separate overlay
  grant enabled service binding. The helper grants pose access to the
  installed package owner only when the Monado reader option is set.
* The legacy Vulkan path requested VK_KHR_image_format_list, which
  this Go driver lacks. The [device probe](../platform/pacific/monado/service/caps)
  reproduced VK_ERROR_EXTENSION_NOT_PRESENT. All six tested creations
  succeeded when the unused requirement was omitted. The runtime clears
  that capability. This does not add support for alternate view formats.

On run 244 unmodified arm64 hello_xr ran through the Android loader with
Vulkan and GLES. Each produced distinct eyes. Both reached 68.78
SurfaceFlinger presentations per second over 6.03 and 6.99 seconds of
observed intervals respectively. Count adjacent timestamps within each
snapshot. The 1.63 s gap in Vulkan sampling spans a capture, so the
snapshots cannot establish continuous delivery there. Presentations
can repeat app frames and do not measure photon latency.

Both bindings also submitted 16 ordered layers. The [calibrated check](../platform/pacific/monado/LAYER-CHECK.md)
passed 504 probes in each of four 2560×1440 captures, covering flat
layers, cylinder and equirect2. Corresponding Vulkan and GLES images
differed by at most two RGB levels per channel across all pixels.
These are runtime checks. Chromium has separate layer API limitations.

### Cubemaps and the two-eye chart

The first cube trial in run 246 failed on both bindings. The independent
allocator test in run 247 accepted all nine combinations of one, two or
six layers with sampling, color writes or both. Adding GPU_CUBE_MAP to
the six-layer image failed for both sampling and combined use.

The [opt-in cube transport](../platform/pacific/monado/service/CUBE.md)
uses a real local cube and a GPU copy at image release into a six-layer
array. It requires extra memory for the cube. The normal release fence
covers the copy. On run 249 both client APIs submitted the flat and
cube-plus-curved 16-layer scenes. All 2,016 calibrated probes agreed
within one RGB code. Comparing Vulkan and GLES across every pixel in
each scene gave a peak difference of two. The background projection
blends with black at its border. The cube instead clamps to edge texels.
The [border test](../platform/pacific/monado/LAYER-CHECK.md) checks the
calibrated rim separately. Interior cylinder and equirect2 edge counts
were unchanged relative to the two run 244 scenes.

A second client draws two differently rotated cubes with alpha. All
928 color probes across the two captures agreed, covering every face
in both eyes. The two APIs produced identical RGB output in the chart.
These are static checks. Dynamic face updates, filtering across seams
and physical rotation remain untested. In six hello_xr captures on runs
244, 246 and 249, the center-only check measured 21.25 to 22.04 pixels
of disparity against 21.67 expected. The central crop excludes unrelated
blue reference-space markers while retaining the face and lens checks.

## What happened to the missing pose?

The original run 229 recorded 96 requests, 95 tracked replies and 95
advancing tracked timestamps. It recorded no reason for the rejection.
There was no observed repeated timestamp among the accepted replies.

Run 242 timed each stage. Of 576 requests, all 575 accepted replies
advanced. On request 25 the gyro and accelerometer were 43.219 and
43.258 ms old. The transport round trip took 40.135 ms and the local
check took 8 µs. Neither raw stream had a gap. The 25 ms age gate
rejected an old packet. This reproduces one mechanism for the earlier
miss. It cannot recover the missing timestamps from run 229.

Run 244 passed all 576 first attempts. A separate injected 35.291 ms
delay produced the expected rejection. One bounded requery took 147 µs
and delivered a gyro sample aged 461 µs. Keep the first-attempt count
and retry count separate. Never mark stale orientation as tracked.

The service also had a distinct prediction issue. It received display
times more than two periods into the future on 164 of 1,081 Vulkan
calls on run 244. The new driver predicts from fresh measured orientation
and angular velocity for up to four periods (55.56 ms at 72 Hz).
It clears history on resets and gaps and leaves position tracking off.
The host rotation sweep passed 21,420 positive cases and 21,504 checks
of the limits. The largest angular approximation error in the synthetic
sweep was 2.78 µrad. It does not establish physical tracking accuracy.

| Run 246 service counter snapshot | Vulkan | GLES |
|---|---:|---:|
| Tracked / requested | 1,391 / 1,393 | 2,257 / 2,260 |
| Predicted beyond the old limit / requested there | 179 / 179 | 17 / 18 |
| Observed presentation rate (Hz) | 68.75 | 69.48 |

### App relaunches and socket recovery

The run 249 startup socket retries coincided with the first 22
untracked Vulkan and 20 untracked GLES callbacks. Later snapshots showed
no further misses. The original reader slept 200 ms after a lost
connection, including after a previously healthy stream. The revised
reader keeps the original deadline across interrupted waits and can
reconnect after 2 ms, with backoff on repeated failures. A local
socket test interrupted the wait eight times. It received the pending
reply after 21.69 ms and timed out without a reply after 50.24 ms.

Run 251 alternated both unmodified clients, then both curved clients,
then the two unmodified clients again. The table uses the last periodic
counter snapshot per session. SurfaceFlinger rates cover only observed
adjacent timestamps. The clients passed the same calibrated central
disparity check, between 22.02 and 22.04 pixels.

| hello_xr | Tracked calls | Fresh packets | Presentations/s | Coverage s |
|---|---:|---:|---:|---:|
| Vulkan | 1,385 / 1,385 | 2,500 / 2,500 | 70.41 | 9.25 |
| GLES | 2,135 / 2,135 | 2,500 / 2,500 | 59.81 | 10.23 |
| Vulkan again | 1,402 / 1,404 | 2,496 / 2,500 | 71.10 | 9.75 |
| GLES again | 2,293 / 2,294 | 2,500 / 2,500 | 69.31 | 10.34 |

All fresh packet timestamps advanced. Both 16-layer captures also passed
504 probes each. The second Vulkan launch lost two calls in the first
500-packet interval, with four rejected packets and up to 33.58 ms in
transport. The second GLES launch lost a call despite fresh packet
arrivals. Its interval included a sample already 23.54 ms old at receipt,
leaving less than a typical 4 ms reader interval before expiry. The
snapshots cannot identify the exact per-call cause. No socket disconnect
occurred in this boot, so recovery after a live connection loss remains
unverified. Do not infer a sustained 72 Hz rate from these brief runs.

## Android sensors and Cardboard

Keep one reader of the BMI055. The optional [sensor HAL](../platform/pacific/linux44/ram-sensors/README.md)
forwards standard samples to Android. The framework also needs its two
sensor feature declarations. The loader and Android applications do not
need direct hardware access. On run 244 an ordinary app received 402
accelerometer events at 199.98 Hz and 401 gyro events at 200.01 Hz.
No invalid samples were observed.

The [Cardboard probe](../platform/pacific/cardboard/README.md) runs
Google's tracker with no access to the private pose socket. It chose the
calibrated Android gyro. Before and after a pause and resume it returned
120 finite unit quaternions, with all 119 adjacent comparisons changing
in each interval. This tests live sensor access and tracker lifecycle.
A controlled physical rotation and a through-lens check are still needed.

## Why nine pages reported no stereo pose

The [original 50-page matrix](pacific-webxr-results.md) counts stereo
viewer poses. Preserve the original counts when reporting alternative
inputs or implementations.

| Page in the pinned site | What happened |
|---|---|
| layers-samples/input-selection-spacewarp.html | The requested Space Warp feature was unavailable. Disabling it changes the test. |
| webgpu/quad-layer.html | XRGPUBinding lacks createQuadLayer. |
| webgpu/cylinder-layer.html | XRGPUBinding lacks createCylinderLayer. |
| webgpu/equirect-layer.html | XRGPUBinding lacks createEquirectLayer. |
| webgpu/cube-layer.html | XRGPUBinding lacks createCubeLayer. |
| layers-samples/media-layer-sample.html | The default Everest stream failed with DEMUXER_ERROR_NO_SUPPORTED_STREAMS. |
| webgpu/media-layer-sample.html | Same demux failure. Both media examples use compositor layers without calling getViewerPose. With the VP8 Bunny substitute each completed 19 callbacks and submitted projection plus two equirect2 layers. |
| layers-samples/proj-multiview.html | Its initial gate accepts OCULUS_multiview alone. Also checking OVR_multiview2 is appropriate, but neither was available in this Chrome context. |
| inline-stereo.html | SecurityError without activation. An activated retry returned NotSupportedError. |

See the [prior controls and API links](pacific-xr-bringup.md). WebXR
here uses ChromePublic 162 and the in-process OpenXR adapter. It has
a different compositor and process boundary from the native Monado run.

## Four multiview-capable VR pages

The [feature checks and runner](../browser/pacific/samples/MULTIVIEW.md)
distinguish the native browser path from the explicit two-instance
fallback. The fifth multiview example uses immersive AR and depth sensing.
GL_OVR_multiview2 and VK_KHR_multiview in the native driver did not
yield a WebGL multiview extension or WebGPU view instancing. The default
ANGLE renderer used Qualcomm GLES 3.2. Forcing ANGLE Vulkan in run 243
repeatedly crashed GPU startup with VK_KHR_image_format_list missing.
The guest returned to its default renderer without faking any features.

Run 243 verified the fallback via controlled responses. Projection,
WebGL selection with Space Warp off, WebGPU selection and Sponza respectively
returned 41, 32, 39 and 34 stereo callbacks. Eye rows at 1280×1440 per
eye had both detail and disparity. WebGPU renders to a wide color target,
resolves MSAA and copies each half into a different XR slice. WebGL
renders directly to the wide target. Compare the interactive camera
when verifying the two views. The timed benchmark locks its cameras.

### Checking the served fork

Run 247 checked the actual fork responses. Sponza was last and its
XR activity took 11.495 s to appear. The immersive request exceeded
the runner budget. Android also killed the cached loopback server,
so an immediate page reload failed. Run 250 tested Sponza first with
an extended request allowance. The fixture served the [integrated
fork](https://github.com/matthargett/webxr-samples/tree/5d67343edd1058dc111d3effae58f1e9543933d8)
using the packed query option. All 322 archive files matched. The
runner verified response hashes with two local dependency URLs
normalized. It did not substitute code in the responses. Each run
granted VR on loopback only and reset it afterward.

| Run 250 in Chrome | Stereo callbacks | Differing pixel pairs on two sampled rows | Select events |
|---|---:|---:|---:|
| Sponza | 35 | 1,264 / 1,095 | — |
| Projection | 41 | 1,032 / 866 | — |
| WebGL selection, Space Warp off | 35 | 1,075 / 818 | 4 |
| WebGPU selection | 30 | 1,156 / 996 | 4 |

All readbacks covered 1280×1440 views. Both WebGPU copies were
verified on all 30 frames. The selects came from automated taps
only when the XR activity was focused. With fixed cameras the WebGL
benchmark recorded 492 completed stereo callbacks and 33.97 fps on
the first load. WebGPU recorded 423 and 28.59 fps. The latter matched
the run 247 score. The four scene passes establish a working fallback
on this fork. The original native multiview paths remain unavailable.

## Where the browser waited

Use the [synchronized Chromium and KGSL trace](../browser/pacific/fences/README.md).
Run 241 captured 34,605 Chrome events with no reported loss. During
the 5.031 s window there were 155 complete XR token handoffs. The
first two-shape load with 4× MSAA and ripple animation measured 31.27
fps. Page scoring samples ten seconds following five seconds of warmup.
The 72 Hz mode requires 68.4 fps. Selection listeners are disabled during
scoring, so this test cannot measure controller latency.

| Run 241 interval | Median ms | p95 ms |
|---|---:|---:|
| JS animation callback | 0.250 | 0.743 |
| XR sync token handoff | 12.187 | 26.036 |
| OpenXrRenderLoop WaitOnFence | 0.151 | 0.385 |
| OpenXR KGSL batch queued to submitted | 14.769 | 29.052 |

The wait call returns quickly while the GPU dependency can remain
pending. Summing 19.2 MHz GPU start-to-retire ticks and normalizing by
completed tokens gave 20.251 ms for CrGpuMain, 1.957 for the OpenXR
context and 7.497 for PrismWarp. WebGPU CPU spans used 13.58 ms per
token. These windows overlap. The browser GPU work alone exceeded
the available 13.9 ms per scan. Skipping the fence could show
incomplete textures.

On run 245 filtering unused ripple buffers reduced workgroups at two
visible shapes from 3,646 to 793. The traced result still used 19.923
ms of CrGpuMain execution per token. Reducing resolution to 640×720 on
the original geometry lowered this to 13.364 ms, with 6.323 ms median
queue delay on the OpenXR context. The following separate histories
include startup. They cannot be used as a matched A/B of the score window.

| Run 245, in order | First load fps | Presentations/s | New stereo pairs/s |
|---|---:|---:|---:|
| Visible meshes only, traced | 29.83 | 46.27 | 23.97 |
| Original 1280×1440 | 31.87 | 36.54 | 19.77 |
| 960×1080 | 32.57 | 69.44 | 31.60 |
| 640×720, traced | 31.53 | 67.00 | 31.00 |

Joining uniquely named MergeFD expirations, sync-only batches and
their immediately following payloads resolves the apparent contradiction
between the fast CPU call and slow GPU dispatch.

| OpenXR batches | Pending / matched | Queued before expiry median / p95 ms | After dependency median / p95 ms |
|---|---:|---:|---:|
| 241 original | 153 / 154 | 14.250 / 27.333 | 0.091 / 1.972 |
| 245 original 640×720 | 164 / 174 | 6.250 / 10.406 | 0.105 / 0.320 |
| 248 lighter 640×720 | 145 / 204 | 2.369 / 7.543 | 0.108 / 0.326 |

The last trace had 36,736 Chrome events, 205 completed tokens, 8.781 ms
median token handoff, 0.157 ms median WaitOnFence, 6.963 ms CrGpuMain,
0.447 ms OpenXR and 9.574 ms PrismWarp GPU time per token. Individual
constituents of a merged fence are unknown. The capture does show that
most queue delay preceded expiration. Raising submit-thread priority
alone cannot remove that wait.

Run 248 used the opt-in PACIFIC_GL_ROLLING scheduler. The old grid put
late submissions back to sleep until a later slot. The new one keeps
the first phase and spaces later starts by at least one scan, starting
immediately if late. It hurt display delivery on heavy content. Keep
the default unchanged. The [lower-geometry diagnostic](../browser/pacific/samples/LOD.md)
retains ripple, 4× MSAA, camera settings and the target, with reduced
tessellation, 97 compute groups at two shapes and one submission per
frame. All modified workloads are separate from the official score.

| Run 248, in order | First load fps | Presentations/s | New stereo pairs/s | Warp sample to present p95 ms |
|---|---:|---:|---:|---:|
| Original 1280×1440 | 39.19 | 19.55 | 15.38 | 336.96 |
| Lighter 960×1080, bundles | 43.60 | 67.71 | 42.05 | 45.04 |
| Lighter 640×720, bundles and trace | 40.75 | 65.21 | 40.49 | 45.05 |
| Lighter 960×1080, direct | 44.68 | 69.08 | 42.94 | 45.05 |
| Lighter 1280×1440, bundles | 41.18 | 67.70 | 38.96 | 45.04 |

A separate interactive check at 960×1080 saw 32 stereo callbacks and
three reads with 843, 790 and 842 differing pixel pairs. The lengthy
display delays on the full workload make speedups in the page counter
alone unsafe to use as a release criterion. The next experiment should
hold geometry fixed, bound outstanding browser work to one completed
pair and measure reuse of that pair while the GPU is occupied.

## CPU hotplug

Five previous logs show CPU 2 and 3 removal together with a maximum
of 1,056,000 kHz for the big cluster. The readings below are from
the last sample in each failing interval. Temperatures are sampled,
so a brief transient between observations cannot be ruled out.

| Run | Battery at entry | Supply at entry (mV) | Sample at core removal (°C) |
|---|---:|---:|---:|
| 195 | 55% | 3,713 | 79.4 |
| 196 | 45% | 3,731 | 73.9 |
| 197 | 52% | 3,846 | 72.5 |
| 198 | 54% | 3,834 | 71.6 |
| 240 | 47% | 3,767 | 67.5 |

The [read-only power monitor](../platform/pacific/linux44/BATTERY-LIMITS.md)
shows that the Go's enabled battery current limiter requests mask
12 and 1,056 MHz. The kernel uses this same frequency and mask
combination on low voltage, high current or low charge. The live
thresholds are 3.3 V with recovery at 3.5 V, 4.2 A with recovery at
3.4 A, and 10% charge. The stock charge reading is taken before
boot. The temporary guest exposed only dpdm and fg_adc under
/sys/class/power_supply. Do not infer instantaneous cell voltage
or an active charge-level voter from the preflight reading.

Run 250's live device tree gave a separate thermal mitigation value of
576 MHz at 90°C, core limit 90°C and hotplug temperature 105°C. This
makes the power limiter the strongest explanation for the joint
frequency and mask signature. There is no event log from the five
older incidents to identify the exact trigger. Across 5,966 polls
in runs 241–251 the mask stayed clear and all four cores remained
online, including a sampled peak of 89.3°C on run 245. Runs 248–251
also recorded no battery voltage or current PMIC interrupts during
the monitored intervals. Keep the protections active and capture
the live state, IRQ increments and mitigation trace at recurrence.
