# Where the Go waits for a frame

The [counter and movie follow-up](pacific-counters.md) identifies the
source of the extra Vulkan page faults, tests A530 selector lifetime
and checks which Cinema timestamps represent plausible intervals.

The three Prism clients produce about 37 stereo pairs/s. A second GPU pass
was costing many of the display updates between those pairs. On the same
Go, we replaced the rotated composition pass with a native portrait window
and the matching Sailfish display extension. SurfaceFlinger handed the
Prism layer to the hardware composer directly. Some warps still missed a
refresh, and a successful post often waited behind another ready buffer.

Run 177 used a 9 ms wake lead. Each app submitted independent 1280×1440
eyes. The panel measured about 71.92 Hz. New visible pairs/s counts changes
in source number over the presentation interval. The app and layer windows
overlap but have different endpoints. The slowest group uses 24 consecutive
submissions.

| Client | App s | Pairs/s | Slowest group | Warp posts/s | Layer presents/s | New visible pairs/s | Missed / expected slots |
| --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| Vulkan | 31.14 | 37.00 | 36.75 | 71.95 | 70.83 | 36.92 | 32/2100 |
| GLES | 30.49 | 37.00 | 36.84 | 71.96 | 71.85 | 37.01 | 2/2099 |
| Dawn | 31.13 | 37.00 | 36.70 | 71.72 | 71.03 | 36.82 | 26/2102 |

All 6,244 presentation timestamps matched native window IDs and present
fences in this run. Vulkan missed 1.52% of expected slots, GLES 0.10%
and Dawn 1.24%. The estimated additional old ticks held across missing
slots were 32, 2 and 25 respectively. The slowest 24-frame group can
still contain a single long frame.

The tests used a stationary headset. No optical tracking, panel illumination
or motion-to-photon measurement was possible. The short windows do not
establish a multi-minute or thermal guarantee. The fourth workload was
Go Cinema, alongside a Home control. Dawn used its GLES backend.

## From a late pose to a present fence

[Frame history](../openxr/prism14/HISTORY.md) joins each native window
frame ID to a stereo pair, late pose and acquire fence. Overlapping layer
dumps provide presentation timestamps. The join uses exact acquire times
and checks each available native present fence. Requested times in the
producer and desired times in the layer can differ. Run 172 matched 3,671
layer rows, with 3,665 exact present confirmations. Six were still pending
at the query. A first attempt on run 171 read history ten posts behind
and failed. Six posts fit the tested history ring.

Times in ms. Ready is the acquire fence. Sample means the end of the late
pose query. Publish means the app handed over the source pair. Medians
come from paired timestamps for each column and need not add together.

| Run | Client | Sample → ready | Ready → latch | Latch → present | Sample → present | p95 | Publish → present |
| --- | --- | ---: | ---: | ---: | ---: | ---: | ---: |
| 172 | Vulkan | 9.77 | 16.66 | 11.96 | 35.59 | 63.26 | 52.89 |
| 172 | GLES | 8.19 | 19.14 | 11.95 | 36.33 | 63.99 | 54.91 |
| 172 | Dawn | 9.66 | 19.51 | 11.99 | 36.55 | 75.13 | 56.45 |
| 177 | Vulkan | 12.75 | 12.11 | 12.19 | 35.70 | 49.64 | 49.62 |
| 177 | GLES | 9.94 | 14.27 | 12.18 | 36.29 | 36.52 | 48.32 |
| 177 | Dawn | 11.56 | 13.06 | 12.15 | 36.28 | 36.58 | 48.62 |

A repeated source can have a new pose. Count a skipped source only between
the first and last displayed source. An old warp in this table exceeded
three 13.9038 ms periods from sample to presentation. The 41.71 ms cutoff
is a diagnostic threshold. A missing refresh is a separate event.

| Run | Client | Lead ms | Presents/s | Pose median ms | Pose p95 ms | Old / shown | Skipped sources |
| --- | --- | ---: | ---: | ---: | ---: | ---: | ---: |
| 174 | Vulkan | 9 | 70.02 | 35.43 | 48.78 | 123/1400 | 2 |
| 174 | GLES | 9 | 71.22 | 36.23 | 36.55 | 46/1419 | 0 |
| 174 | Dawn | 9 | 70.61 | 36.26 | 48.28 | 77/1399 | 8 |
| 175 | Vulkan | 3.5 | 70.93 | 44.04 | 44.43 | 1922/2078 | 2 |
| 175 | GLES | 3.5 | 71.10 | 44.65 | 44.88 | 1818/2076 | 1 |
| 175 | Dawn | 3.5 | 69.98 | 44.65 | 44.89 | 1751/2051 | 5 |
| 176 | Vulkan | 7.5 | 69.50 | 46.82 | 48.37 | 834/1463 | 2 |
| 176 | GLES | 7.5 | 71.83 | 34.78 | 35.01 | 12/1513 | 0 |
| 176 | Dawn | 7.5 | 69.55 | 34.89 | 48.82 | 367/1469 | 8 |
| 177 | Vulkan | 9 | 70.83 | 35.70 | 49.64 | 255/2069 | 2 |
| 177 | GLES | 9 | 71.85 | 36.29 | 36.52 | 3/2098 | 0 |
| 177 | Dawn | 9 | 71.03 | 36.28 | 36.58 | 70/2077 | 5 |

For 177, the median sample-to-ready times split by new and repeated
pairs were Vulkan 16.36 / 6.87 ms, GLES 13.70 / 4.31 ms, Dawn 14.59 / 5.14 ms. The timewarp workload can wait behind source
rendering.

The 3.5 ms lead was too late for a single common setting. After swap, the
native window reports the next advisory compositor deadline. In 175, 1,375
of 2,078 Vulkan latches fell about two periods beyond it. The comparable
GLES and Dawn counts were 1,463 of 2,076 and 1,223 of 2,051. A blocking
swap can move that reference forward. Use those offsets to compare phase. The deadline is advisory. At 7.5 ms GLES missed only two
slots. Vulkan and Dawn each missed at least 50. Single runs can land on
different queue phases. These measurements do not select a universal lead.

### Was there work ready to latch?

The first ratio counts the next displayed buffer already ready when the
previous frame latched. For each long interval estimate the first missing
latch from the previous presentation, one panel period and the measured
median latch-to-present time. Include superseded posts when looking for
the earliest ready fence. Early and late require at least 1 ms of margin.
The rest are uncertain. Skipped posts count unshown worker IDs across the
whole interval. One gap can span multiple refreshes.

| Run | Client | Next ready / known | Gaps | Early | Late | Uncertain | Skipped posts |
| --- | --- | ---: | ---: | ---: | ---: | ---: | ---: |
| 172 | Vulkan | 737/1254 | 196 | 194 | 1 | 1 | 198 |
| 172 | GLES | 923/1249 | 195 | 195 | 0 | 0 | 196 |
| 172 | Dawn | 786/1162 | 298 | 298 | 0 | 0 | 302 |
| 174 | Vulkan | 593/1399 | 37 | 15 | 6 | 16 | 36 |
| 174 | GLES | 800/1418 | 13 | 13 | 0 | 0 | 14 |
| 174 | Dawn | 682/1398 | 25 | 17 | 1 | 7 | 25 |
| 177 | Vulkan | 897/2068 | 32 | 5 | 8 | 19 | 33 |
| 177 | GLES | 1117/2097 | 2 | 2 | 0 | 0 | 2 |
| 177 | Dawn | 986/2076 | 26 | 10 | 5 | 11 | 20 |

Run 172 had ready work before nearly every estimated missed opportunity.
The post could still wait for the previous display transaction. The next
useful test is to bound already-ready work before sampling a pose, with
an explicit escape for a late acquire. Waiting for an entire GPU queue
would also block the next source and can undermine asynchronous warp.

### Independent 2.5 second traces

SurfaceFlinger commit attempts, previous frame pending, previous GPU and
HWC miss flags, GPU layer draws, app latches and MDSS commits are separate
observations. A flag can persist across commits. Trace endpoints can split
a transaction. The PMU window preceded the trace window.

| Run | App | Commits | Pending | GPU flags | HWC flags | drawLayers | Latches | MDSS |
| --- | --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| 172 | Vulkan | 178 | 33 | 35 | 0 | 145 | 145 | 145 |
| 172 | GLES | 177 | 27 | 31 | 0 | 150 | 150 | 151 |
| 172 | Dawn | 179 | 47 | 49 | 0 | 132 | 132 | 132 |
| 174 | Vulkan | 180 | 1 | 0 | 1 | 0 | 177 | 176 |
| 174 | GLES | 180 | 2 | 0 | 2 | 0 | 178 | 178 |
| 174 | Dawn | 178 | 3 | 0 | 4 | 0 | 174 | 175 |
| 174 | Cinema | 75 | 0 | 75 | 0 | 74 | 75 | 75 |
| 174 | Home | 10 | 0 | 0 | 0 | 0 | 5 | 8 |

The landscape control still used CLIENT with ROT_90 in 173. A native
portrait APK alone also used CLIENT in 172. With the matching SDM extension
and the native window, the same portrait Vulkan test in 173 showed DEVICE
with transform 0. In 173, still using 512×576 sources, GLES and Dawn
rose from 62.17 and 57.03 presents/s to 71.22 and 70.82. Landscape
Vulkan stayed at 60.44. The larger 174 build had no Prism drawLayers
calls. For the 529 matched latch markers in 174, per-client median
differences from native latch time were 0.11–0.14 ms. No GPU virtual
memory fault or display underrun event appeared in these Prism traces.
A short trace cannot exclude either problem elsewhere.

## CPU, memory faults and GPU pressure

Each row is an eight-second foreground process sample from run 174.
The collector also measured SurfaceFlinger and the hardware composer.
User-mode hardware counts use per-task enabled/running-time scaling.
L1 refills and prediction misses are aggregate PMU events. Threads that
start after attachment can escape sampling. The PMU supplies neither the
instruction address nor a timestamp for individual cache misses.

| App | Minor faults / timestamped | Major | Cycles | Instructions | L1D refills | L1I refills | Branch misses / predictions |
| --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| Vulkan | 5,783 / 5,785 | 0 | 1,522,043,679 | 294,636,969 | 8,873,526 | 21,836,254 | 5,949,806 / 51,608,772 |
| GLES | 1,753 / 1,753 | 0 | 1,949,935,154 | 339,888,734 | 10,077,554 | 27,364,337 | 8,823,550 / 60,655,827 |
| Dawn | 1,755 / 1,755 | 0 | 3,079,047,290 | 654,548,994 | 13,759,690 | 35,658,539 | 11,852,784 / 110,840,679 |
| Cinema | 2,246 / 2,218 | 0 | 2,109,588,868 | 326,293,567 | 9,745,286 | 22,489,244 | 9,188,211 / 57,018,271 |

Across six Prism windows in 172–173 the streams agreed with process
totals for all 19,134 minor faults in the attached app, SurfaceFlinger
and HWC processes combined. The apps accounted for 17,984. In 174 the Vulkan and
Cinema counts differ. The process and ring boundaries are consecutive
reads, and task churn matters. Exclude incomplete rows from fault timing
claims. In 174 Vulkan, PrismWarp accounted for 1,728 process minor faults,
Thread-2 for 2,974 and ART Profile Saver for 1,039. The three Prism SF samples
recorded 157, 160 and 145 minor faults. System-wide major faults near
Cinema startup cannot be assigned to a specific playback frame.

Run 177 used the lighter instrumentation. Its cold launches took 1.91 s
for Vulkan, 1.38 s for GLES, 1.64 s for Dawn and 1.04 s for Cinema.

In 172, a fault in any attached process fell in the prior 3 ms for 13/81
missed and 72/491 delivered Vulkan slots. GLES had 5/96 versus 43/476
and Dawn had 12/131 versus 72/442. A missed slot time is interpolated
from adjacent presents. This check does not implicate general page
faults as the primary cause of those misses. Dawn consumed about twice
the Vulkan app CPU cycles despite similar output cadence.

The A530 observations below are *device-wide raw deltas* from 174. They
include other display work. They are useful for follow-up experiments
with a fixed selector set. Counts have no implied byte or spill units.

| App | Raster supertiles | GMEM reads / writes | GPR writes | Local loads / stores |
| --- | ---: | ---: | ---: | ---: |
| Vulkan | 20,589,290 | 469,548,336 / 510,663,144 | 10,728,189,481 | 2,962,623,104 / 0 |
| GLES | 20,619,843 | 470,036,428 / 794,353,012 | 10,044,688,105 | 136,401,808 / 0 |
| Dawn | 20,619,513 | 470,016,000 / 898,878,936 | 11,040,186,795 | 409,171,664 / 0 |
| Cinema | Unavailable | Unavailable | Unavailable | 0 / 0 |

KGSL returned EBUSY for local-memory bank conflicts. The held-selector
run acquired and released 25 other events. Some counters advanced in
lockstep, regressed or contradicted their parent totals. The
[counter report](../platform/pacific/linux44/COUNTERS.md) quarantines
suspect readings. Even the remaining events cannot establish physical
tile SRAM overflow or shader compiler register spills. Zero reported
stores cannot rule them out. A claim of specific spills would require
matching shader machine code or validated compiler and hardware telemetry.

## Improving clarity without dropping reflection updates

The old uniform 512×576 source shaded only 16% of the output pixel count.
The new [lighting profile](../openxr/prism14/scaling/LIGHTING.md) uses
640×720, half width and height, every submitted frame. That is 56.25%
more source pixels. Reflections, objects and both colored lights still
update with every pair. The [near checker](../openxr/prism14/scaling/DETAIL.md)
and grout use a new ray at every 1280×1440 output pixel and fade to the
source in the distance. The single-sample scene uses four indirect taps
instead of six, skips impossible shadow tests and approximates some fog
and sky lighting. This is a partial full-resolution resolve. The moving
silhouettes and reflections still have lower spatial resolution.

In 174, 864 valid Vulkan samples averaged 14.39 ms scene, 1.07 ms
indirect lighting and 2.61 ms resolve, 18.07 ms total. The earlier
640×720 scene alone took about 19.5 ms under different display settings.
This comparison cannot isolate individual shader changes.

[Portrait captures](../openxr/prism14/SERIES.md) were taken after timing.
All three clients in runs 174–177 passed the lens mask, eye order and
positive disparity checks against the earlier Android 7 and 14 captures.
The two eyes each contain 1280×1440 pixels. Across 174 and 175 the
20–80% transition widths near the lower floor narrowed by 11.65–17.74%
relative to 163. At 3,313 matching projected checker crossings the median
widths changed from 3.14–3.25 to 2.54–2.66 px. Some contrasts decreased.
The independently animated scenes and unsynchronized poses limit the
comparison. Static frames cannot rule out shimmer during head motion.

## Cinema has a different cadence

The fourth app played a six-second, 180-frame 768×216 HEVC diagnostic
clip through the Android software decoder and direct SurfaceView path.
The clip exercises audio and video scheduling. It does not stress a full
1080p stereo decoder. Count unique callback matches and layer presents
separately. Layer history may miss the edges of the playback window.
A 30 fps movie on a 72 Hz panel normally spans two or three refresh
periods per image. A gap over 50 ms exceeds that regular pattern.

| Run | Matched callbacks | Longest callback-reported interval ms | Observed presents | Longest layer interval ms | Layer gaps over 50 ms |
| --- | ---: | ---: | ---: | ---: | ---: |
| 172 | 180 | 79.7 | 180 | 69.6 | 2 |
| 173 | 180 | 112.9 | 176 | 139.0 | 8 |
| 174 | 180 | 83.0 | 179 | 125.1 | 7 |
| 175 | 180 | 118.0 | 180 | 125.1 | 8 |
| 176 | 180 | 103.9 | 178 | 111.3 | 10 |
| 177 | 180 | 100.9 | 180 | 111.2 | 7 |

All runs returned all 180 callbacks. Several raw timestamp gaps
exceeded 100 ms. Later tracing showed that initial timestamps can
precede release or latch. Treat these early values as unverified.
The first-to-last callback result alone is insufficient
for a smooth-playback claim. Prism's private producer frame IDs are
unavailable for the codec surface. Do not infer per-frame IMU age there.

## What memory can an app use?

In 171 the RAM guest pinned a 479.19 MiB framework volume. In 172 the
same verified, read-only volume used a [USB host reader](../platform/pacific/linux44/HOST-FRAMEWORK.md).
Unneeded clean pages could be reclaimed. Idle MemAvailable rose from
1,400.2 to 1,881.3 MiB. Roughly 408 MiB crossed USB during boot. The
SurfaceFlinger startup interval lengthened from 67.61 to 77.90 seconds.
Avoiding the initial full upload moved estimated boot completion from
113.11 to 109.96 seconds of guest uptime. The host must remain connected.
An equivalent local, read-only storage-backed volume needs its own tests
before any standalone memory or startup claims.

[Active samples](../platform/pacific/linux44/ACTIVE-MEMORY.md) in MiB.
Each numbered column is median MemAvailable. Minimum and unused columns
are for 177. Unused is median MemFree. Gains compare 177 with 171. The
order was Home, Vulkan, GLES, Dawn and Cinema. Earlier cached apps affect
later clients. Samples every 2–3 seconds can miss brief pressure.
Cinema had only a few active samples per run.

| Client | 171 | 172 | 174 | 175 | 176 | 177 | Minimum | Unused | Gain |
| --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| Vulkan | 1195.5 | 1689.5 | 1675.1 | 1676.9 | 1680.4 | 1677.9 | 1675.8 | 282.2 | 482.4 |
| GLES | 1163.7 | 1628.8 | 1585.3 | 1629.9 | 1616.0 | 1615.5 | 1609.5 | 233.8 | 451.8 |
| Dawn | 1139.5 | 1604.9 | 1520.5 | 1593.1 | 1578.6 | 1555.2 | 1554.0 | 173.4 | 415.7 |
| Cinema | 1158.0 | 1622.9 | 1588.3 | 1624.9 | 1630.6 | 1630.2 | 1629.6 | 163.4 | 472.2 |

1.6 decimal GB is 1,525.9 MiB. 1.6 GiB is 1,638.4 MiB. The less instrumented
runs cleared the first threshold at the sampled times. They did not
consistently clear the second. Fully instrumented Dawn in 174 fell to
1,515.9 MiB. Earlier [stock measurements](pacific-queue.md#available-memory)
gave 1,789.6 MiB idle and 1,730.3 / 1,703.8 / 1,700.9 MiB after the
Prism windows. They used different sample times and system services.

A loop-only cache advisory in 174 reduced Buffers from 267.68 to
22.23 MiB. This increased immediately unused pages. Counting it as a
second gain in MemAvailable would double-count reclaimable memory.
The untrimmed 173 run recorded 40 direct reclaim stalls in the switch
to Cinema. Run 174 recorded none. No global cache flush or swap was used.

### A real 200 MiB allocation

The [guarded shell probe](../platform/pacific/linux44/APP-HEADROOM.md)
checked all 51,200 pages after timing, with Vulkan still active. Run
175 passed in 189.9 ms. Run 176 passed in 206.9 ms. On 177 the probes
ran sequentially. Each had 51,200 minor faults, zero major faults and
no direct reclaim, compaction stalls or swap. Free contiguous memory
(CMA) is a separate resource. The kernel may use it for movable pages.

| 177 mapping | Touch ms | Through resident check ms | Worst 8 MiB ms | CMA KiB before / resident / after |
| --- | ---: | ---: | ---: | ---: |
| Private | 171.96 | 180.80 | 17.21 | 25,248 / 0 / 25,372 |
| Shared anonymous | 256.31 | 266.33 | 26.82 | 25,448 / 25,324 / 25,324 |

With the shared mapping, Shmem grew by 204,588 KiB. Its page-touch time
was 49% longer in this single ordered comparison. Preallocate pools at
load time and measure graphics allocations before adopting this path.
A low free CMA reading alone does not prove a failed allocation. The
post-sequence probe in 175 correctly refused to run when its free-page
reserve was 340 KiB below the guard. The probe also declined in 177
with 122,420 KiB of free non-CMA pages. The paired results used no background app termination or changes
to app allocators.

Across runs 175–177 there were no additional USB backing reads, direct
reclaim, compaction stalls or swap activity inside the sampled app windows.
The lowest sampled transition in 177 was 1,538.8 MiB, only 12.9 MiB
above 1.6 decimal GB. The system recorded eight major faults in the
sample interval around the first Cinema frame in each of those runs.
Successful page migrations in those intervals were 2,570, 2,821 and
2,878. Those are system-wide observations. Trace allocation and decoder
startup together before attributing the movie gaps to them.

## How to reproduce the comparison

Use the [RAM lab](../platform/pacific/linux44/LAB.md) on the same board
with a private copy of the matched vendor inputs. Follow the
[display setup](../platform/pacific/linux44/COMPOSER.md) and the
[panel instructions](../openxr/prism14/PANEL.md). Build the SDM extension
volume locally. The device images and vendor files stay outside the repo.
Use an authenticated, temporary guest with both storage controllers off.

* 171 used the sealed volume. 172 enabled host backing. 173 added the
  SDM extension, with native orientation for GLES and Dawn. 174–177 used
  native orientation for all three and enabled the loop cache advisory.
* 172–174 used the eight-second PMU collector and separate 2.5 s traces.
  174 also enabled Vulkan timers. 175–177 used identical RAM images and
  client APKs with frame history, without PMU, trace or GPU timers. The
  runtime lead changed. In 176 an incorrect display upload delayed the
  boot until the verified volume arrived. We shortened its windows.
  The cache advisory ran earlier during startup in 176 and 177. Buffers
  regrew. In 177 the host read an empty uptime sample during a file
  replacement and issued the advisory early. Compare MemFree and boot timing accordingly.
* Keep the same arm64 runtime inputs, calibrated mesh and IMU. In the
  [Prism build](../openxr/prism14/README.md), set the following options
  in addition to the private dependency paths.

```sh
export USE_IMU=1 USE_VK=1 PACIFIC_WARP=1 PACIFIC_FAST_WARP=1
export PACIFIC_GRID=1 PACIFIC_GRID_ANCHOR=1 PACIFIC_GRID_LEAD_US=9000
export PACIFIC_APP_HZ=37 PACIFIC_EYE_BUFFERS=2 PACIFIC_PANEL_NATIVE=1
export PACIFIC_FRAME_HISTORY=1 XR_PERF=0 XR_RENDER_WIDTH=640
export XR_SHADOW_CULL=1 XR_DETAIL=1 XR_BEAM_LOD=1 XR_GPU=0
unset XR_EYE_WIDTH
./build.sh
./clients.sh
./default-runtime.sh
./verify.sh
python3 -B -m unittest test_history test_backlog
python3 -B history.py "$RUN" --json
python3 -B backlog.py "$RUN"
```

Collect the focused layer every 1.28 seconds, store the actual log,
then take screenshots and allocation samples outside timing. The private
collector on the device preceded the stricter packaging checks in the
published harness. The latter passed host build and isolation checks.
All seven runs used RAM boots. Before and after hashes matched for both
boot partitions on every return to Android 7.1.1.
