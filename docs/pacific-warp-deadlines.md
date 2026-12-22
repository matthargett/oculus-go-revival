# Can the GPU finish timewarp before the next scan?

See [WebGPU pass costs and native scan misses](pacific-frame-budget.md) for the follow-up on the 37 fps target and the 40 missed scans.

On one Oculus Go at 72 Hz, giving the Adreno governor a timewarp deadline
cut measured missed scans from **1,999 to 40**. Delivery stayed above
71.5 presentations/s in each 30-second window. This is a native Vulkan
transport test with a light producer. Results for the WebGPU input
benchmark are separate below.

## How to reproduce

Apply the optional [kernel patch](../platform/pacific/linux44/WARP-DEADLINES.md)
with `--warp-deadlines`, use the [RAM guest delegation](../platform/pacific/linux44/warp-access.h)
and build [Monado](../platform/pacific/monado/service/DEADLINE.md) with
`PACIFIC_DEADLINE=1`. No frequency floor, higher ceiling, clock pinning
or thermal-policy override is required. The mount exception covers a
single attribute and is only suitable for the isolated RAM guest with
a pinned Monado APK. A production service needs an authenticated package
identity and an SELinux policy.

Run [the two-minute test](../openxr/direct-ahb/CADENCE.md) in separate
RAM boots with the same kernel, app and service. Vote for 72 Hz and set
the lab IPC mode to 43. Use `deadline-on` and `deadline-off` with no
other GPU experiment active. This trial writes the acquired OpenXR
image via Vulkan and an Android hardware buffer, 1280 × 1440 per eye,
with a two-second warm-up and no timed readback. See the [separate
pixel checks](pacific-direct-images.md). Presentation counts use
adjacent SurfaceFlinger fences. A missing history interval cannot
establish either a miss or a success. The pose interval starts at the
compositor lookup and ends at the display fence. A photodiode would be
needed to measure actual light output.

## Measured native delivery

The feedback run went first. The guest was Android 14 on Linux 4.4.302.
Both kept `msm-adreno-tz` and minimum power level 7. The application
transferred two fences per frame with no reuse stalls. No native or WSI
presentation timestamps disagreed with matched SurfaceFlinger records.

| Metric | No hints, boot 281 | With hints, boot 280 |
| --- | ---: | ---: |
| App frames/s | 68.499 | 70.199 |
| Fresh sources/s displayed | 54.63 | 69.95 |
| Presentations/s including repeated sources | 55.11 | 71.59 |
| Covered display seconds | 118.919 | 119.544 |
| Missed scans | 1,999 | 40 |
| Skipped render slots / unpresented warps | 1,675 / 324 | 0 / 40 |
| GPU warp median / p95, ms | 7.977 / 12.660 | 5.552 / 5.621 |
| Pose to present median / p95, ms | 35.415 / 35.505 | 21.523 / 21.603 |
| TSENS first / median / peak, °C | 60.5 / 60.5 / 65.3 | 55.0 / 56.8 / 58.9 |
| Clock samples at a reported cap | 0 of 224 | 0 of 223 |

| Elapsed seconds | No hints, presentations/s | With hints, presentations/s | With hints, fresh sources/s | With hints, peak °C |
| --- | ---: | ---: | ---: | ---: |
| 0–30 | 36.28 | 71.59 | 70.26 | 56.0 |
| 30–60 | 50.31 | 71.72 | 69.82 | 57.6 |
| 60–90 | 67.29 | 71.56 | 69.82 | 57.9 |
| 90–120 | 67.01 | 71.52 | 69.93 | 58.9 |

The control stayed at 133 MHz until about 47 seconds, then rose to
214 MHz. Its warp still took about 8 ms against a typical 6.6 ms submit
budget, enough to lose a scan of pose freshness even after throughput
improved. With feedback the sampled frequencies were 315 MHz (144),
401.8 MHz (52), 510 MHz (23) and 560 MHz (4). The 315 MHz fixed-floor
experiment previously measured 71.48 presentations/s for ten seconds.
The trials cannot establish an energy saving or an advantage over a
fixed floor. The colder start, different run order and short duration
also preclude a steady-state thermal claim. All four CPUs were online
in all 89 timed thermal samples.

## Why some scans still went missing

Monado offers a finish time derived from the locked display phase.
The kernel filters GPU duration times submission frequency, then
chooses the lowest permitted operating point expected to fit the
remaining budget. At 148.83 s uptime, 1.756 million estimated cycles
and 4.713 ms of budget requested 401.8 MHz. At 149.36 s, 1.751 million
cycles and 5.893 ms requested 315 MHz. These are requests. The table
above uses a separate clock sampler.

The kernel accepted 8,727 writes including warm-up and rejected one
late hint. Monado skipped that scan and continued. All 120 sampled
edges agreed with the reconstructed phase. Median and p95 sampled
write times were 25.9 and 113.1 µs. The highest interval peak was
2.934 ms. On shutdown, Monado cleared the vote and the observed clock
returned to 214 MHz.

Of 40 long display intervals, 33 crossed skipped warps and 7 displayed
a late warp before dropping its successor. In 24 of the 40 drops, pose
to submit took over 2 ms. Even subtracting the largest successful write
in each enclosing interval left 20 of 38 bounded drops above 2 ms.
Eight had over 2 ms between submission and acquisition after deducting
GPU duration. These sets can overlap. A late acquisition against the
early estimate alone is a poor miss detector. There were 352 late
acquisitions but only seven late valid presentation fences. Rerun
`deadline.py LOG --sf TIMELINE` to inspect the join.

Next, split pose-to-submit timing around CPU wakeup, layer preparation,
queue ownership and the sysfs write. Compare equal-temperature runs
in both orders and include a long 315 MHz control with power telemetry
before enabling this by default.

## Browser cross-check

Boot 282 used the final changes, including the stricter UID parser and
a lock covering the suspend reset. The native trials preceded those two
hardening changes. The stock Chrome 162 APK ran the corrected WebGPU
input-selection diagnostic with the original mesh, render bundles,
ripple, four samples, two outstanding submissions and 1280 × 1440 per
eye. It still uses two passes and its original transport. No patched
Chromium or native browser multiview is implied.

| Metric | Earlier boot 277 | Boot 282 with hints |
| --- | ---: | ---: |
| Completed frames over 60.02 s | 1,611 | 1,622 |
| Browser fps | 26.84 | 27.02 |
| Displayed fresh sources/s | 26.82 | 27.02 |
| Presentations/s | 69.97 | 69.82 |
| Missing scans | 116 | 126 |
| Pose to present median, ms | 21.47 | 21.47 |
| GPU warp median, ms | 3.737 | 3.765 |
| Samples at 652.8 MHz | 109 of 110 | 110 of 110 |
| Hottest TSENS sample, °C | 81.2 | 83.6 |

The older session is context only. Its guest setup and preceding workloads
differed. The six ten-second browser rates on 282 were 24.17, 29.17,
27.11, 27.37, 28.81 and 25.51 fps. None met 37 fps. The p95 frame gap
was 50.3 ms and the maximum was 378.4 ms. Of 4,189 covered display
intervals, 2,557 used a tracked rewarp of the same source. A higher
presentation rate cannot replace fresh simulation and input updates.

The kernel accepted 4,921 hints during the session and cleared the
request at the end. The actual clock fell to 214 MHz, then 133 MHz.
No cap was sampled. The guest retained its thermal and battery limits,
with a separate host stop at 85 °C for this trial. The sampled peak
leaves little room for additional sustained load. There is no room
above the sampled clock for this policy to request. Reaching 37 fps
requires reducing a mean frame interval of 37.0 ms to at most 27.0 ms.
Measure queue wait and per-pass GPU timestamps with the same mesh and
resolution before changing the work or attributing the gap to GPU
saturation.

The host rebuilt the unmodified kernel image byte-for-byte and checked
10,162 export and CRC entries after each kernel change. All three boots
used `fastboot boot`. Both boot partitions matched the saved SHA-256
digests before and after each trial. The headset returned to Android
7.1.1 after each run.
