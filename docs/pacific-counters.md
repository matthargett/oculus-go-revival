# Why Go counters disagreed, and what delayed frames

On an Oculus Go running temporary Android 14 / Linux 4.4.302 boots, three
independent mechanisms showed up. Live KGSL counter changes sometimes
returned a block's busy-cycle count under other event names. Vulkan
repeatedly faulted in short-lived command pages on the CPU. Cinema
changed clock sources at startup and sometimes waited an extra display
period after decoding.

## How to get repeatable A530 readings

The [A5xx fault detector](https://github.com/LineageOS/android_kernel_google_marlin/blob/81dd0ed4bd78799e5313771e7abd9f13293fcf83/drivers/gpu/msm/adreno_a5xx.c#L3051-L3056)
reserves shader processor (SP) events 1, 53 and 39. That leaves nine of
twelve physical slots. A profile sharing event 53 fit. Replacing it and
requesting ten additional selectors made the last request fail with
EBUSY. We retained fault detection and dropped two global memory events.
All 24 GPU requests then succeeded, including local memory bank conflicts.

We checked the disposable guest as root with Android perf hardening off,
kernel perf_event_paranoid at −1, and the separate KGSL perfcounter
switch at 1. These were private test settings. The public collector does
not relax system policy. Android CPU profiling permissions cannot add
hardware slots or verify a GPU event selector.

| Run | When counters were programmed | Observations |
| --- | --- | --- |
| 179 | Acquire per app with ordinary power management | GLES local loads and SP busy both read 2,017.944 million/s. All four Vulkan raster counters read 530.923 million/s. |
| 180 | Acquire per app, disable SP/TP power collapse and raise the idle timeout from 80 to 1,600 ms | All 120 command waits returned success. No startup crossed a sampling interval. Vulkan still had duplicate raster, texture and cache series. |
| 181 | Acquire at Home and hold through idle and GPU startup, normal power | Startup generation advanced from 37 to 57 before Vulkan. All 24 allocations were reused. No busy aliases in the three demos. |
| 182 | Hold through startup in reverse allocation order | All 24 events moved slots. In each Prism demo 22 of 24 rates agreed with run 181 within 1%. |

The median differences across the 24 events were 0.024% for Vulkan,
0.092% for GLES and 0.063% for Dawn. Differences use the larger
magnitude as denominator. GLES and Dawn used identical APKs in both
runs. Vulkan changed the way commands were recorded and had a frozen
left eye in 182, so its order comparison has an additional variable.
Vulkan LM loads measured 370.234 and 370.324 million/s. The corresponding
bank conflict rates were 58.894 and 58.938 million/s. In the movie, only
the first four seconds were comparable because 182 changed generations
on tick 5. Matched GMEM read rates were 55.337 and 54.885 million/s.

KGSL has [two programming paths](https://github.com/LineageOS/android_kernel_google_marlin/blob/81dd0ed4bd78799e5313771e7abd9f13293fcf83/drivers/gpu/msm/adreno_perfcounter.c#L689-L758).
The running GPU gets ring commands. On startup the driver programs
retained assignments directly. Completion of a command was insufficient
evidence that the requested event remained selected. In run 180 all six
gaps over 4 ms between successive demo or player programming completions
ended on suspicious counters. These gaps include scheduling. We could
isolate the live programming path but could not determine the precise
hardware write or restore that lost a selector.

Use [the held profile and software-only epoch log](../platform/pacific/linux44/GPU-SLOTS.md).
Discard increments across GPU restarts, regressions and pairs that track
their own busy control. In 181 the movie returned to idle during tick 6.
Fifteen slots rolled back. Exclude ticks 6–8 even for the other counters.
An earlier trial (178) stopped responding during experimental register
readback. The last captured SP and TP reads contained a hardware sentinel.
The guest recovered to stock. Subsequent instrumentation adds no register
access. No direct selector probe is included.

### What the remaining events measure

Run 181, millions of device-wide events per second. The demos use eight
seconds, Cinema the first five. Each demo produced about 37 pairs/s.
The separate eyes resolve at 1280×1440, with scene effects at 640×720.

| App | Supertiles | Local loads | Local stores | Local bank conflicts | GMEM reads | GMEM writes |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| Vulkan | 2.573 | 370.234 | 0 | 58.894 | 58.682 | 63.823 |
| GLES | 2.574 | 17.058 | 0 | 0.421 | 58.698 | 99.164 |
| Dawn | 2.574 | 51.147 | 0 | 0.957 | 58.696 | 112.235 |
| Cinema | 0.351 | 0 | 0 | 0 | 55.348 | 35.546 |

Vulkan's high local activity survived the measurement controls. Equal
local channel counts in GLES and Dawn also survived. The seven unique
embedded Vulkan SPIR-V modules validated. Their explicit stores target
shader outputs. Driver-generated scratch traffic, tile resolves and
global memory traffic cannot be separated into per-shader spill counts
with this evidence. Neither a zero store counter nor nonzero bank
conflicts prove whether the compiler spilled. GMEM traffic alone cannot
establish tile or SRAM exhaustion.

The [follow-up with shader and render-target captures](pacific-gpu.md)
separates these paths, reproduces the stale first eye across fences and
checks two multiview replay workarounds. It also includes a positive
register-spill control and a measured reduction in scratch use.

## Why Vulkan faulted three times as often

Run 181, eight seconds per app, ordinary recording without phase probes.
Minor and major counts are process deltas. CPU hardware counts cover
the monitored application threads. Short-lived threads can escape
sampling. The CPU counters do not include GPU memory transactions.

| App | Minor faults | Major | L1 data refills | L1 instruction refills | Branch misses |
| --- | ---: | ---: | ---: | ---: | ---: |
| Vulkan | 5,488 | 0 | 8,366,346 | 21,411,992 | 5,759,225 |
| GLES | 1,738 | 0 | 9,496,276 | 26,573,498 | 8,420,090 |
| Dawn | 1,726 | 0 | 12,624,776 | 34,146,846 | 11,263,657 |
| Cinema | 3,400 | 0 | 10,742,746 | 24,883,396 | 10,391,154 |

Of 5,488 Vulkan process faults, **4,387** sampled faults hit bionic
memset at libc.so+0x53008 with a return address of
vulkan.msm8996.so+0x11dddc. The driver had just asked to clear memory.
A separate 2.5 s trace showed 835 producer and 537 warp KGSL mappings,
each 4 KiB. The kernel supplies these write-combine pages on first touch.
This is CPU mapping churn during recording. The traces provide no evidence
of storage reads or GPU address faults causing that count.

Every one of 294 complete producer intervals contained nine of those
events. All 573 complete warp intervals contained three. At 37 and 72 Hz
that predicts 4,392 events in eight seconds. In a second boot (179) the
phase probes placed the recurring nine at command begin (1), render-pass
begins (7) and command end (1). Each warp had one at each stage.
[Offset checks, timing joins and limits](../openxr/prism14/faults/findings.md)
include the matching driver and libc build IDs.

### Reusing recorded commands

Both native multiview replay experiments removed the recurring CPU
faults. Both failed the motion test. For two raw captures, only 45
of 460,800 central green pixels in the left eye changed by more than
eight levels in 180, versus 125,198 on the right. Adding the Vulkan
simultaneous-use flag in 182 gave 86 versus 135,273. Ordinary recording
gave 126,759 versus 128,336. Static stereo checks alone missed this.
Neither failed mode is offered as a working renderer.

The final test (184) used the same warp library in both launches and
replaced only the Vulkan producer inside the guest. All four frames
passed the stereo, orientation, motion and calibrated disparity checks.
Disparity moved from 14 to 15 px in both pairs. Measurements end before
the separate screen captures.

| Recording strategy | Process minor faults / 8 s | Driver fill site | Pairs/s | Warps/s | Layer presents/s | Missed periods / observed intervals |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| Ordinary native multiview (181) | 5,488 | 4,387 | 37.00 | 71.78 | 69.99 | 26 / 941 |
| Cached warp, ordinary multiview (184) | 3,752 | 2,664 | 37.03 | 71.83 | 69.61 | 31 / 934 |
| Cached warp and separate eye passes (184) | 1,084 | 0 | 37.00 | 71.99 | 71.25 | 9 / 953 |

[Warp reuse](../openxr/prism14/cache/README.md) removed the warp site.
The remaining 837 mappings in its separate trace came from the scene.
The [two-pass option](../openxr/prism14/cache/SCENE.md) also eliminated
those mappings. ART Profile Saver accounted for 1,036 of the remaining
1,084 process faults. The two-pass variant ran first. The two monitored threads used
695.7 million cycles combined in the two-pass test versus 838.4 million
in the multiview test. The 95th percentile pose sample to layer present
was 36.33 ms versus 49.35 ms. These short
13–14 s layer samples do not establish sustained performance, a cause
for every miss, or a multiview speedup. Both options default off.

## Why Cinema had long intervals

We used a six-second 30 fps HEVC/AAC stereo diagnostic at 72 Hz. The
composer advertised one mode. A normal interval is two or three refreshes
(27.8 or 41.7 ms). We counted intervals over 50 ms only between adjacent
matched requests with distinct presents and a plausible release order.
These are layer timestamps, not optical measurements.

At startup frame zero used the playback head before an audio sink
timestamp existed. The next two requests were 70.64 and 63.27 ms apart.
[Waiting for a fresh sink timestamp](../platform/pacific/linux44/cinema/PACING.md)
removed that jump with a 160 ms fallback. The apparent 111 ms first
display interval in 179 cannot be trusted. Its first presentation stamp
preceded the release call by 1.51 ms. In 180 another release had a stamp
38.94 ms too early. The [interval checks](../platform/pacific/linux44/cinema/INTERVALS.md)
also exclude missing logs and shared presents.

| Run | Layer and release lead | Checked intervals | Over 50 ms | Longest checked ms |
| --- | --- | ---: | ---: | ---: |
| 179 | Landscape, original clock, 15 ms | 175 | 2 | 55.61 |
| 179 | Landscape, wait for sink, 15 ms | 173 | 5 | 55.70 |
| 179 | Landscape, wait for sink, 34 ms | 179 | 10 | 69.51 |
| 179 | Repeat 34 ms | 177 | 7 | 55.64 |
| 180 | Portrait, rotated video, 34 ms | 177 | 9 | 55.67 |
| 180 | Portrait, panel order, 34 ms | 168 | 3 | 69.55 |
| 181 | Portrait, rotated video, 15 ms | 165 | 4 | 55.66 |
| 181 | Portrait, panel order, 15 ms | 178 | 3 | 55.68 |
| 182 | Portrait, rotated video, 15 ms | 175 | 4 | 55.68 |
| 182 | Early trace, rotated video, 15 ms | 174 | 3 | 55.65 |
| 182 | Early trace, panel order, 15 ms | 175 | 4 | 55.66 |
| 184 | Portrait, aligned panel order, 15 ms | 178 | 1 | 55.63 |
| 184 | Repeat, aligned panel order, 15 ms | 177 | 2 | 83.40 |

In the first 11 launches, 52 of the 54 checked long intervals had
releases at least 5 ms early. Of 19 with [matched trace stages](../platform/pacific/linux44/cinema/STAGES.md),
all 19 latched later relative to target (median increase 9.96 ms).
The median extra time between latch and present was 12.17 ms. The
14 rotated cases showed a median GPU queue-to-retire change of only
0.03 ms. One more caveat from 182 is that a layer timestamp matched a
display commit but preceded that frame's latch by 7.03 ms. The stage
analysis rejects such matches. Keep the 15 ms default. More lead did
not reliably help.

The later gaps had more than one cause.

* In 181 the original movie required a 90° rotation and GPU composition.
  Frame 101 took 55.60 ms. Its request was 33.35 ms after the previous
  one, the latch slipped 9.38 ms, and the delay from GPU retirement to
  present grew by 13.53 ms. The GPU job itself took 8.52 ms versus
  8.68 ms previously. SurfaceFlinger's acquireBuffer took 16.45 ms,
  including 15.91 ms for FramebufferSurface.
* In the panel-order control HWC handled the movie. Median request to
  present fell from 22.34 to 9.04 ms. Frame 42 still took 55.68 ms.
  Its request gap was 33.63 ms. Latch delay grew by 12.61 ms and the
  wait to enter PresentDisplay grew by 5.66 ms. PresentDisplay itself
  took 0.87 ms. All seven long intervals across these two trials had
  releases 11.37–14.47 ms ahead of target.
* A different case occurred in 180. The panel-order decoder outputs
  around frame 15 were separated by 61.81 ms. The release was 11.98 ms
  late against the audio sink. A 45.31 ms request gap and an extra
  24.24 ms of presentation delay explain the 69.55 ms interval.

### Avoid a cropped decoder buffer in the panel-order test

The panel-order layer bypassed GPU composition. The 216×768 picture
used a 256×768 buffer and crop, and the first proof failed the expected
luma threshold. Edges around a nominal 600 px image were about 605 px
apart. With [padding to 256 and a centered 854×2560 surface](../platform/pacific/linux44/cinema/PANEL.md)
the edges were 599.9 px apart and both layers used DEVICE composition.
The unchanged verifier matched frame 79 to the correct eyes. Mean
luma error was 6.07 and 6.09 against the correct eyes, 7.53 and 7.41
when swapped. The proof and the timing runs were separate.

Across all 13 launches we could compare 2,271 adjacent pairs. There
were 57 over 50 ms. Of these, 54 were submitted at least 5 ms early and
21 of 22 fully traced cases had a later latch relative to target.

For the 15 ms lead portrait runs the median request-to-present delay
was 22.65 ms with rotation, 9.30 ms in panel order and 9.15 ms in
aligned panel order. The aligned runs each returned 180 callbacks and
179 distinct layer timestamps with no steady audio underruns. All
three long intervals were in the first half second. On the second
launch the interval between decoded outputs reached 92.06 ms around
frame 14. The compressed sample had already been fed 226.62 ms earlier.
This measures output availability and cannot isolate CPU decode time.
That frame's request slipped by 52.69 ms and the display interval was
83.40 ms. The next investigation should measure decoder preroll and
buffer availability before starting the audio clock.

The test uses a small software-decoded clip. A panel-order re-encode
changes decoder cost even though counterrotation reproduces all decoded
YUV samples and the AAC packets match. It isolates a display cost. It
does not establish full-length playback, 60 Hz operation, or support
for arbitrary movie encodings.

## Test boundary

Boots 178–184 were RAM-only. The host ran out of scratch space during
183 and the USB-backed framework failed before deployment. We excluded
that boot, verified storage and repeated the test with identical inputs.
Both boot partitions matched the original SHA-256 hashes before and
after every trial. Stock Android 7.1.1 and its policies were restored by
reboot. These changes are experiments in the temporary Android 14 stack.
No shipping driver, device images, raw traces or calibration data are
included.
