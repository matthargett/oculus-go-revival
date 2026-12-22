# ChromePublic 162 with Monado on the Go

See the [follow-up tests](pacific-compatibility.md) for native WebGL multiview,
original AVC and AAC, Vulkan CTS results and updated performance numbers.

The Android 14 guest can run a Chromium WebXR client against the
out-of-process Monado compositor. The Android loader discovers the
runtime through the temporary ODM manifest. The service owns the
surface and reads the Go orientation sensor. WebXR uses the browser's
normal XR host activity. No app-supplied surface getter is needed.
These are local diagnostic sessions with loopback permission and
OpenXR/WebXR feature switches. There was no physical controller,
through-lens test or Play services in this series.

## What the benchmark measures

The benchmark fixes the cameras, disables interactive selection, warms
up for five seconds, then scores the first ten seconds. First-load
throughput below is in completed page frames per second. The stock
page itself targets 95% of 72 Hz, or 68.4 fps. A 37 fps project goal
is a separate threshold. Use the interactive mode to check eye
disparity. Sampling both layers in the benchmark would change the
workload.

| RAM run | WebGPU at 1280 × 1440 per eye, 4× MSAA | Stereo callbacks including warmup | First load fps |
| --- | --- | ---: | ---: |
| 252 | Reference | 254 | 18.08 |
| 252 | Reduced tessellation, render bundles | 267 | 19.05 |
| 252 | Reduced tessellation, direct draws | 274 | 18.77 |
| 253 | Original tessellation, grouped direct draws | 279 | 18.90 |
| 253 | Same with two submissions outstanding at most | 275 | 19.02 |

These are single runs. Only the reference uses the unmodified page.
The [queue experiment](../browser/pacific/samples/QUEUE.md) keeps both
eyes together, submits once, and admits another frame when a slot opens.
All 275 completion promises resolved. The two-slot limit was reached.
The scored median callback occupied 2.9 ms, completion notification
took 44.1 ms, and starts were 52.9 ms apart. GPU work and notification
overlap. Exclude the first two instrumented attempts because a
shadowed variable caused observer exceptions. The corrected observer
has a full callback lifecycle regression test.

## Timewarp and queueing

The Go displayed an approximately 13.904 ms scan period. Nominal
72 Hz scheduling uses 13.889 ms. Even this small difference moves the
sampling point by an entire scan over about 13 seconds. The
[presentation analyzer](../platform/pacific/monado/service/TIMING.md)
correlates the Monado producer with the specific SurfaceView. Use
adjacent SurfaceFlinger fences in one poll to count skipped submissions.
Gaps in the capture do not establish a missed scan. A callback,
a new source pair, a warp submission and a display fence are separate
events.

| Run 253 after 3 s trim | Adjacent matched intervals | Presented Hz | New pairs/s | Missing scans | Pose to present p50 / p95 ms |
| --- | ---: | ---: | ---: | ---: | ---: |
| Grouped original, direct | 832 | 67.16 | 17.68 | 59 | 23.74 / 30.40 |
| Grouped original, two-deep direct | 741 | 67.89 | 18.87 | 44 | 25.02 / 30.49 |

In the bounded run, 534 intervals reused a source with tracked
timewarp. The median warp took 3.42 ms on the GPU. Samples reached
acquisition readiness in 5.08 ms, then waited another 19.46 ms to
present at the median. Of the submissions sampled 3–4 ms before an
edge, 18 of 70 were absent from the presentation history. For 7–8 ms
lead the count was 0 of 72. These observations motivated the phase
experiment. They cannot measure physical motion-to-photon latency.

## Why exposing an extension name failed

Run 254 exposed the format-list name to all arm64 clients of the
temporary vendor HAL. ANGLE reached Vulkan 1.1.87, then rejected
three ES 3.0 context requests. [The ANGLE analysis](../browser/pacific/angle/README.md)
identifies the missing provoking-vertex support and a second blocker
for native multiview. Chromium fell back to ANGLE GLES 3.2. The first
four requests to enter immersive VR all failed. After restarting the
browser with the default graphics route, two packed WebGL controls
passed. Projection had 35 stereo callbacks and input selection had
33. WebGPU reported 32 stereo callbacks, but lost the device on
readback. No native draw was observed.

The capability APK localized a separate HAL problem. Nine list
queries failed, whereas the same query without the list followed by
image creation **with** that list succeeded in all nine cases.
The [adapter and driver notes](../platform/pacific/graphics/format-lists)
explain the conservative query and the separate Gralloc1 cube check.

## What the revised driver path fixed

In run 255 all nine format-list queries and allocations succeeded,
including arrays and cubes. Fifteen views worked. All six external
imports and all eleven 128 × 128 render checks passed. Enumeration
reported a single revision-1 entry, and a truncated output array
returned VK_INCOMPLETE. This applies to arm64 clients using the Android
loader in the opt-in guest. No 32-bit, protected image or full Vulkan
CTS result is available.

The [driver comparison](../platform/pacific/graphics/format-lists/README.md)
identifies the same unsupported input chain behavior on the 821 and
835. The separate cube allocation failure occurs in the Android
mapper. Retain the mip restriction. Vulkan can then import a six-layer
hardware buffer directly. GLES cube storage import crashed before the
application could check its GL error. The [mixed configuration](../platform/pacific/monado/service/CUBE.md)
retains that API's face copy. The compositor uses its graphics mesh in
this configuration. The allocation and format-list changes do not add
WebGPU view instancing, flat shading or line rasterization support.

## Scene loading and timing

Sponza in run 255 took 5,229 ms for a startup draw. The next application
prediction jumped 1,084 ms ahead. The longest GPU fence wait was only
85 ms. Once loaded, a 4.58 s interval had 271 matching native-window,
Vulkan presentation and SurfaceFlinger timestamps. It delivered 59.20
presentations and 6.58 new pairs per second, with 55 unpresented warps
and four skipped render slots. The median warp GPU time was 7.07 ms.
The next page timed out. Closing the session can leave a static source
on screen. The loaded interval uses uptime 228.122330–232.707512 s
and excludes conflicting display timestamps at 239–242 s.

The optional mode 5 caps predicted work at 2.5 display periods, allows
one more for rounding and limits the effect of each startup stall on
future predictions. It keeps the GPU fences, sensor guard and timing
records. To reproduce this trial start with the format-list and cube
volumes, build with `PACIFIC_BOUNDED=1 PACIFIC_VK_CUBE=1`, then stage
the matching client and service. Follow the [sample instructions](../browser/pacific/samples/README.md)
using the standard ZIP, loopback browser and CDP observer. Use
[scene mode](../browser/pacific/samples/MULTIVIEW.md) for disparity,
then [queue controls](../browser/pacific/samples/QUEUE.md) for scores.

## Video

Chrome reported no supported streams for the original 4300-square
H.264/AAC file and a 640-square control. A VP9 Profile 0 and Opus
transcode returned a first frame in 219 ms in MP4 and 150 ms in WebM.
The [browser measurement](../browser/pacific/samples/VP9.md) identifies
a software decoder. The [Venus test](../platform/pacific/linux44/VENUS.md)
independently confirmed three correct single-frame 1080p hardware
decodes via the kernel. Android 14 still needs a vendor codec service
or a V4L2-backed Codec2 component, buffer import, hardware registration
and sustained playback checks. A successful decoder ioctl cannot
resolve Chromium's AVC/AAC stream selection failure.

The WebGPU media control in run 256 used
`XRMediaBinding.createEquirectLayer`. It played for 3.264 seconds with
that layer active, 101 additional video frames, no newly reported
drops and 41 video presentation callbacks. Including startup and
preroll, 73 frames were dropped. The browser selected VpxVideoDecoder
and OpusAudioDecoder. The media page supplied no stereo pose count.
Its post-result session shutdown timed out before the WebGL test.
This verifies advancing video in an active immersive layer. It cannot
establish eye alignment, hardware decoding in Chrome or movie-length
stability.

## Four scene controls

Each tested application rendered two full-sized 1280 × 1440 eye
regions. The controls change the sample code to use instanced packed
stereo. The WebGPU control copies the packed regions into two array
slices. No native WebGL multiview or WebGPU view-instanced draw was
observed. Counts below are pixel pairs differing between eyes at the
sampled rows, with separate nonuniformity checks on both eyes.

| Page | Run | Stereo callbacks | Differing pairs |
| --- | ---: | ---: | --- |
| WebGL multiview projection | 255 | 37 | 941, 783 |
| WebGL input selection | 254 | 33 | 656, 0 |
| Sponza | 255 | 32 | 1,261, 1,279 |
| WebGPU input selection | 256 | 32 | 279, 744, 284 |

These tests require at least one row with disparity. One selection
row was identical. They verify neither motion vectors nor optical
quality. No physical selection was made. The WebGPU run timed out
after readback during `XRSession.end()`. The following WebGL page
timed out navigating. Its request appeared in the server log later.
All nine Monado service shutdowns completed. To separate page exit
from rendering, run with `PACIFIC_XR_SETTLE=1` and check the
[session exit log](../browser/pacific/samples/AUTOMATION.md).

## Full resolution with render bundles

Run 256 used the original grids, 793 compute groups, 4× MSAA,
two 1280 × 1440 slices, a single submission per pair and a two-slot
limit. The first load scored 186 frames in 10.011 s, **18.58 fps**.
Including warmup, all 219 submissions resolved, 438 bundles executed
and the queue peaked at two. Callback execution was 2.3 / 8.2 ms
median / p95. Completion notification was 47.6 / 93.6 ms, with a
682.5 ms maximum. The longest callback interval reached 711.3 ms.

For a comparable display interval, run `pickup.py` on the service log,
then use its bounds in `audit.py`. This ten-second interval ends at the
first warp using the final fresh source. The browser and compositor
measure different clocks and start and stop independently.

```sh
python3 -B pickup.py "$LOG"
python3 -B audit.py "$LOG" "$SF" --trim-ms 0 \
    --start-ns 196352838357 --end-ns 206352838357 --phase-bins
```

In run 256 all 698 matched display timestamps agreed across native
history, Vulkan WSI and SurfaceFlinger. The 697 intervals covered
9.997 s at 69.72 presentations/s. There were 151 source changes,
537 tracked rewarps, 22 missing scans and 18 submitted warps absent
from display history. Pose lookup to presentation was 21.49 / 21.60 ms.
Warp GPU time was 3.40 / 4.26 ms. In 12 of 18 clock samples the GPU
ran at 652.8 MHz. No sampled GPU thermal cap changed.

Monado reported a median 33.56 ms from client begin to delivery,
18.49 ms of fence waiting, 0.15 ms further scheduling and zero
planned sleep. These intervals can overlap frames. A 700.95 ms
begin-to-delivery outlier occurred before the wait. There were 111
system-wide major faults between uptime 195.82 and 199.22 s.
That correlation cannot identify the faulting process or explain
the whole stall.

Of 186 complete waits in the interval, 183 were scheduled after their
requested display time. The timestamp of 34 completed pairs never
appeared in a warp. The next pair reached scheduling within 10.63 ms
in all 34 cases. The earlier mode 1 direct control lost one of 190
in the equivalent window. This comparison also changes encoding and
cannot isolate the cause. The next trial keeps both GPU fence checks
and gives an overdue pair up to one scan to reach compositor pickup
when a newer pair is ready. Enable with `PACIFIC_HANDOFF=1` and
`PACIFIC_VK_CUBE=1`.

## Pickup under contention

RAM boot 257 used mode 6. Every measured completed source below appeared
in a warp. An appearance counts as compositor pickup. The separate
SurfaceFlinger column uses consecutive pairs of actual display fences.

| 4× MSAA, ripple enabled | Page fps | Fresh pairs/s | Display Hz | Matched s | Pairs held / observed | Missing scans |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| Original, 1280 × 1440, bundles, two slots | 20.58 | 19.96 | 70.12 | 9.969 | 38 / 199 | 18 |
| Reduced, 960 × 1080, direct | 31.57 | 31.67 | 71.57 | 8.620 | 2 / 315 | 3 |
| Reduced, 640 × 720, bundles | 34.22 | 34.21 | 71.42 | 9.997 | 10 / 342 | 5 |

The 701, 618 and 715 matched presentation timestamps in those rows each
agreed exactly across native history, WSI and SurfaceFlinger. At native
resolution one warp log record was missing. All 199 scheduled sources
had positive matches. The strict presentation analysis excludes the
interval spanning that gap. There were 500 tracked repeats and 199
fresh changes across 699 matched intervals. Pose lookup to display
was 21.50 / 21.59 ms median / p95. All 272 submitted pairs resolved,
including warmup. The 38 contested slots waited 7.05 / 10.81 ms
before pickup. Of 199 submissions, 193 still reached scheduling after
their requested display time. A smoother display can still show old
content. Both time warp and the extra hold have costs.

Median begin to delivery took 31.99, 27.04 and 24.19 ms respectively.
Client fence waits were 18.80, 9.25 and 6.05 ms. Warp GPU durations
were 3.34, 3.39 and 4.51 ms. The native run sampled 652.8 MHz in
16 of 18 GPU polls. The 960-wide run sampled 315 MHz in all 18 polls.
The 640-wide run sampled 214 MHz in 16 of 19 polls. These differences
motivate a frequency comparison. Different grids, encoder, operating
points, queue policy and launch order prevent a direct attribution
to render bundles.

To repeat the workloads with the same source pins, set
`PACIFIC_XR_SETTLE=1`. Use the [queue controls](../browser/pacific/samples/QUEUE.md)
with `PACIFIC_ENCODER=bundle PACIFIC_MESH=original PACIFIC_QUEUE=two`
for the first row. For the other rows use the [LOD controls](../browser/pacific/samples/LOD.md)
with the indicated scale and encoder and default queue and mesh.

A separate full-resolution interactive run used the original meshes,
3,646 initial ripple workgroups, 64 bundle executions, and 32 stereo
callbacks. The two array slices differed at 284, 718 and 281 sampled
pixel pairs. WebGL input selection passed again with 33 stereo frames
and 657 and 0 differing pairs. All five sessions returned to a visible
page in 1.63–3.99 seconds. The longer stalls from run 256 did not recur.

## Does keeping the GPU at a higher clock help?

Run 258 repeated the lighter workloads with the same Monado service
and [a temporary 510 MHz minimum](../platform/pacific/linux44/BATTERY-LIMITS.md).
The governor, power limits and upper operating points were unchanged.
All 55 clock polls in the three display windows read 510 MHz. The
first two workloads changed launch order relative to the original
full-resolution trial, which was omitted on this boot. These single
runs cannot establish a repeatable slowdown.

| Per eye, reduced mesh | Page fps | Fresh pairs/s | Display Hz | Matched s | Client begin to delivery p50 / p95 ms | Client fence p50 / p95 ms |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| 960 × 1080 direct | 30.77 | 30.82 | 71.35 | 8.759 | 27.08 / 45.23 | 3.685 / 7.423 |
| 640 × 720 bundles | 32.52 | 32.51 | 71.32 | 9.997 | 27.50 / 42.78 | 0.033 / 2.508 |
| 640 × 720 direct | 33.06 | 33.01 | 71.42 | 9.997 | 26.60 / 41.45 | 0.031 / 2.364 |

For the first row the full SurfaceFlinger join rejected one recorded
acquisition 0.696 ms before Monado's submission timestamp. The cause is
unknown. The table uses the contiguous interval after that record
(180875394046 through 189648629302 ns). The independent full interval
had 714 matching native and Vulkan display times at 71.42 Hz and 30.75
fresh pairs/s. The page scores use their entire first loads.

The bundle workload's median warp GPU duration fell from 4.51 to
2.15 ms. Fences were often already signaled. At 37 fps there are only
27.03 ms per frame, and even at half width and height the median
client interval alone is close to that budget. Begin to delivery can
include browser scheduling, GPU work and transport. It cannot be
attributed to CPU execution alone. The next useful trace would join
Chromium's XR callback, Dawn submission, shared image access and IPC
delivery by frame ID. Increasing the GPU minimum alone did not help.
Leave it disabled.

After the scores the minimum reverted from level 3 to its initial
level 7 at uptime 257.936 s. Readback confirmed restoration. The
specific guard that triggered was not logged. A separate poll at
259.54 s reported 75.9 °C. The subsequent full-size packed WebGPU
test completed 33 stereo callbacks and differed at 301, 723 and
300 pixel pairs. Session end took 9.21 s, with the same page visible
again after 9.59 s. The revised observer completed cleanup.

## Scope and safety

All seven trials (252 through 258) used one temporary boot each.
Both boot partition hashes matched the same baseline before and
after every trial. Stock Android 7.1.1 on slot B remained the boot
target. All four cores stayed online at the sample times. The highest
observed TSENS value was 78.1 °C. The battery limiter's hotplug mask
was clear in 4,271 polls. These are short, unattended tests on a
single USB-connected headset. They do not bound peak current between
samples or establish sustained thermal behavior, battery life or
optical motion-to-photon latency.

The integrated host checks passed 99 Linux lab tests, 12 sample
Python tests, 47 Node tests, 33 archive rewrite checks, 12 Monado
parser tests, three C pacing tests and the format-list query mock.
The ANGLE experiment passed source application and isolated policy
checks only. A rebuilt Chromium, native browser multiview, the 37 fps
target and full Vulkan conformance remain open.
