# Go compositor cadence and memory in Android 14

The Go can render more than 36 new stereo pairs per second in all three
Prism demos. The timewarp thread can post at the measured panel rate.
SurfaceFlinger still skips some of those posts. The following measurements
separate these three stages. All tests used one stationary Pacific EVT.
The Linux 4.4.302 tests used temporary RAM boots. Each returned to Android
7.1.1 with matching before and after SHA-256 digests for both boot partitions.

See the [later frame and memory study](pacific-latch.md) for direct
hardware composition, higher detail, per-frame pose age and the USB-backed
framework trial.

## Frame cadence

The apps used the Android OpenXR loader and two independent 1280×1440
eye textures per frame. The scene retained the two lights, screen-space
indirect lighting, reflections, volumetric shadows and checkerboard.
The results below use 512×576 single-sample shading per eye and a uniform
linear resolve with fixed foveation disabled. This is reduced shading resolution even though the output
textures cover the full eye. GPU timers and pixel readbacks were off.

On boot 168 the worker used the measured refresh period and took one
Choreographer phase sample at startup. The apps requested 37 Hz for the
headroom test. The shortest complete measurement was 32.43 s.

| Backend | App s | Pairs | Pairs/s | Slowest 24-frame window | Posts/s | Actual presents/s | Median / p95 delay (ms) | Longest app gap (ms) |
| --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| Vulkan | 35.68 | 1,320 | 37.00 | 36.34 | 71.93 | 67.04 | 33.34 / 47.02 | 47.93 |
| GLES | 32.43 | 1,200 | 37.00 | 36.76 | 71.96 | 68.35 | 33.22 / 45.71 | 41.37 |
| Dawn on GLES | 32.43 | 1,200 | 37.00 | 36.73 | 71.95 | 64.67 | 33.56 / 53.25 | 68.56 |

The app counter starts after 12 warmup frames. Use complete consecutive
24-frame groups ending before the first memory tick. Worker counts omit
the startup window and stop at the last included client report. For
presentation, collapse 19 overlapping dumps of the focused surface,
discard pending fences and count skipped refreshes from the gaps. The
traces span about 28 s per app. Vulkan missed 136 ticks, GLES 99 and
Dawn 203. Desired-to-actual presentation delay is a queue proxy. It
does not include the whole rendering pipeline or optical response.

### What changed

* Boot 162 used FIFO presentation and the old worker. Its short
  126-interval samples gave median delays of 48.37 / 48.01 / 46.46 ms
  in Vulkan / GLES / Dawn order.
* Boot 163 moved the Vulkan window wait outside the queue lock, used
  MAILBOX when available, requested asynchronous EGL swaps, retried on a
  fixed schedule and enabled the small-angle projection path. With
  576×648 shading, the medians fell to 33.98 / 35.55 / 35.59 ms.
  The worst observed Vulkan producer lock stall after startup fell from
  39.0 to 4.0 ms. These changes ran together.
* Boot 164 tested a 37 Hz producer at 576×648. All three apps kept up.
  Vulkan occupied the GPU 99.77% of the time during the hardware sample.
  Actual presentations averaged 66.22 / 70.68 / 66.25 Hz.
* Boot 165 found a client bug. Each renderer failed before frame one
  when the runtime returned two images for a three-element array.
  Reinstalling a three-image runtime in RAM allowed the first-frame
  audit. A shared clock without a panel phase sample fell as low as
  43.71 presentations/s on Dawn. Do not enable it on its own.
* Boot 167 used the corrected clients with two images per eye and
  synchronized the app to every second warp. The 13.9038 ms measured
  refresh period gives 35.96 pairs/s. Actual presentation rates were
  69.87 / 69.27 / 67.37 Hz. A strictly even 2:1 cadence and a strict
  36.00 fps floor cannot both hold at that measured refresh rate.
* Boot 168 ran the producer independently and skipped texture reads
  where all three channel masks reject a pixel. The signed arm64 runtime
  and demo native libraries rebuilt byte-for-byte from the integration
  checkout. Short KGSL samples gave 88.11 / 79.61 / 79.71% busy.

## Display service check

The APKs were byte-identical across 168, 169 and 170. On 168 the vendor
composer logged 11,363 idle timer errors. Giving that process access to
the panel idle timer reduced this to zero on 169 and 170. The shell
could not write the timer. Requests to change `dynamic_fps` still failed.
These runs used the fixed 72 Hz mode. They do not validate mode changes.

On 169 the hardware composer and SurfaceFlinger had a real-time priority
limit of zero. Boot 170 allowed just those two services to request up
to priority 2. Eight threads ran as FIFO at priority 2, including
RenderEngine and TimerDispatch. The effective capability masks stayed
zero. Two SurfaceFlinger scheduling requests still failed and its main
thread stayed under the normal policy. The logs had nine FIFO errors
on 169 and two on 170.

| Boot | Backend | App s | Pairs/s | Slowest 24 | Posts/s | Presents/s | Median / p95 delay (ms) |
| --- | --- | ---: | ---: | ---: | ---: | ---: | ---: |
| 169 | Vulkan | 35.67 | 37.01 | 36.68 | 71.93 | 66.84 | 33.58 / 47.68 |
| 169 | GLES | 32.43 | 37.01 | 36.77 | 71.96 | 68.51 | 33.12 / 45.66 |
| 169 | Dawn on GLES | 32.43 | 37.00 | 36.68 | 71.95 | 64.28 | 33.54 / 54.42 |
| 170 | Vulkan | 34.35 | 37.03 | 36.42 | 71.89 | 66.34 | 33.40 / 48.00 |
| 170 | GLES | 32.44 | 37.00 | 36.64 | 71.92 | 66.84 | 33.20 / 46.97 |
| 170 | Dawn on GLES | 32.47 | 36.96 | 35.10 | 71.96 | 64.45 | 33.49 / 55.07 |

On 170 the first measured 24-frame Dawn window included an 84.77 ms
gap and fell to 35.10 pairs/s. Its remaining 49 windows exceeded 36.
The same APKs on 168 and 169 exceeded 36 in every measured window.
These short runs cannot establish sustained thermal performance.

The scheduling changes did not produce a consistent delivery gain.
The priority limit is therefore opt-in with `--display-rtprio`.
Both modes passed the image build and isolation checks.
For each presentation gap longer than 1.5 periods, estimate the first
missed refresh as the prior actual presentation plus 13.9038 ms. Compare
it with the next presented frame's ready timestamp. On boots 168–170
the frame was marked ready at least 5 ms before that estimated refresh
in 1,386 of 1,387 gaps. The
[LineageOS frame tracker](https://github.com/LineageOS/android_frameworks_native/blob/lineage-21.0/services/surfaceflinger/FrameTracker.cpp)
reports desired, actual and ready times in that order. The ready fence
alone cannot establish whether a buffer was eligible for latching.
Measure the latch, HWC commit and present fences together before
reducing the scene resolution further.

## Stereo checks across Android versions

1. Earlier Android 7 diagnostics at 1280×1440 compared the lighting
   layers and resolved eyes before submission. The stored logs showed
   zero per-eye copy error. This was a separate full-resolution run.
2. On Android 14 boot 165 the first warped window in each backend was
   checked against both released textures using the measured late
   rotation, the calibration mesh and independent bilinear sampling.
   Across 442,368 sample positions, mean error per eye was 0.0051 to
   0.0057 on an 8-bit channel scale. Using the opposite eye gave 3.16
   to 3.25. No sampled channel differed by more than eight levels.
3. Captured three different times per app on stock and on boot 163.
   These runs used 576×648 shading with the stock foveated mapping and
   the trial uniform mapping. After undoing lens geometry, the median
   disparity was 14–16 pixels on Android 7 and 13–15 on Android 14.
   Green coverage overlap was 99.88–99.89%. The trial had separate
   red and blue edges. The stock screenshot showed little color
   separation. All 30 negative controls failed as expected, including
   swapped, duplicate, stale and truncated inputs.

The last stage is an Android screen capture. The runs were independent
and animation times differed. These checks cannot establish physical
scanout, the best chromatic correction, head tracking under motion or
motion-to-photon latency.

## Available memory

Median of five kernel snapshots about 250 ms apart, in MiB. Idle stock
was awake with proximity simulated. The RAM guest was awake after
installation and before opening Prism Home. The apps ran in the order
shown. Stock force-stopped each between tests. Android 14 retained
cached processes from earlier apps, about 29 MiB PSS by Dawn. The memory
samples precede the PSS dump and any screenshot in that activity.

| Phase | Android 7.1.1 | Android 14 baseline 163 | Compact guest 164 | Compact + two buffers 167 | Headroom run 168 |
| --- | ---: | ---: | ---: | ---: | ---: |
| Idle | 1789.6 | 1417.3 | 1435.5 | 1434.5 | 1432.1 |
| Vulkan | 1730.3 | 1190.5 | 1256.3 | 1263.8 | 1263.9 |
| GLES | 1703.8 | 1167.5 | 1183.5 | 1195.1 | 1196.0 |
| Dawn | 1700.9 | 1130.5 | 1157.3 | 1171.0 | 1172.2 |

Use `MemAvailable` to estimate system headroom. A process cannot assume
it may allocate that amount. The 168 Dawn sample had 175.1 MiB unused
and 1,172.2 MiB available including reclaimable memory. Foreground
PSS was 24.1 / 25.4 / 31.9 MiB. Graphics memory can be missing from PSS.

The RAM boot keeps 482.28 MiB in three sealed volumes. This is a major
cost of the lab. An installed system would have different cache and
storage behavior. Subtracting the image size cannot predict how
much RAM it would make available to an app.

* The compressed framework saves 19.37 MiB continuously and 38.73 MiB
  while both upload and sealed copy coexist. It keeps all files. Class
  preload changed from 6.40 to 6.42 s and the SurfaceFlinger boot interval
  from 51.78 to 52.02 s in the first two trials. Foreground app launches
  were slower in the second trial. The clocks, app rate and thermal
  starting conditions varied.
* Double buffering removes one RGBA8 texture per eye. The nominal
  allocation saving is 14.06 MiB per active app. The Android window queue
  and GPU command buffers remain separate.
* On 164 the kernel recorded 73 / 32 / 29 direct reclaim events during
  app transitions and none in steady rendering. A 20 MiB increase to
  the background reclaim watermark on 165 coincided with fewer stalls
  but changed the headroom formula, and that run needed a relaunch.
  The published profile leaves the watermark unchanged.
* On 167 one advisory released clean blocks from the verified outer
  loop device. Buffers fell from 257.88 to 23.48 MiB. The kernel already
  counted these pages as reclaimable. Both 167 and 168 showed zero
  direct reclaim, compaction stalls or swap activity in the monitored
  counters. No services were removed.
* On 166, a thermal hotplug event left two cores online during setup.
  The authenticated early-return marker ended that run. The interactive
  governor on 167 kept all four cores online, at the cost of a 67.43 s
  SurfaceFlinger boot interval. Stock interactive load thresholds were
  paired with lower peak ceilings of 1.59 and 1.82 GHz. The 168 trial
  allowed 2.15 GHz on the faster cluster. A request to lower that ceiling
  after the shell privilege drop failed. It remained at 2.15 GHz. Boot
  took 65.18 s. The published option uses a fixed 1.82 GHz ceiling.
  Cold launches on 168 took 1.715 / 1.360 / 1.522 s versus
  1.381 / 1.024 / 1.308 s on 163. Startup and thermal effects still
  need repeated controlled runs before selecting end-user defaults.

## Reproduce in the private lab

See [the guest build](../platform/pacific/linux44/STAGE-FRAMEWORK.md)
and [the OpenXR build](../openxr/prism14/README.md). Add
`--compact-activities --trim-loop-cache --interactive-cpu` to the
activity profile. Keep the original APEX and metadata inputs. Use the
compact volume only in a guest pinned to its digest. The following
switches select the benchmark configuration.

```sh
export PACIFIC_WARP=1 USE_IMU=1 USE_VK=1 PACIFIC_FAST_WARP=1
export PACIFIC_EYE_BUFFERS=2 PACIFIC_GRID=1 PACIFIC_GRID_ANCHOR=1
export PACIFIC_APP_HZ=37 XR_RENDER_WIDTH=512 XR_SHADOW_CULL=1
export XR_PERF=0 XR_GPU=0 PACIFIC_WARP_AUDIT=0
```

The measured [panel phase](../openxr/prism14/PACING.md) and thermal
results apply to this unit. Always separate [app timing](../openxr/prism14/scaling/README.md),
[worker and presentation timing](../openxr/prism14/QUEUE.md),
[memory sampling](../platform/pacific/linux44/MEMORY.md),
[readback](../openxr/prism14/WARP-AUDIT.md) and
[screen captures](../openxr/prism14/SERIES.md). Keep device-specific
calibration, signed APKs and extracted firmware private.
