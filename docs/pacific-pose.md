# Go head tracking and conditional buffer latching

See the [follow-up on the modified compositor, controller response and stereo queue](pacific-response.md) for the on-device tests after run 210.

The [earlier scheduler experiment](pacific-scheduler.md) isolated the
display and warp threads. We tested two ways of getting a newer head
pose on the same Android 14 guest. Both used native Vulkan, the 36 Hz
Prism scene, two resolved 1280×1440 eyes, 640×720 shading per eye and
72 Hz rotational timewarp. A scan measured 13.9038 ms.

## Why a pending image waits

In boot 209, the two startup properties for unsignaled latching were
unset. That selects [AutoSingleLayer](https://source.android.com/docs/core/graphics/unsignaled-buffer-latch)
on this branch. Under this policy a lone simple buffer update can pass
the transaction readiness check with its acquire fence still pending.
The consumer must honor the fence before using the buffer.

The [decision traces](../openxr/prism14/LATCH-POLICY.md) give a more
precise answer than just comparing acquire and latch timestamps.
In 209 the layer missed 39 periods across both full windows. The nested
traces included 33 missed periods. Thirty had a pending image at an
intervening commit. All 30 had the same rejection for this layer.
The only denied bit was `eAutoRefreshChanged`. In three cases the
image became ready between rejection and latchBuffers entry. In one
case it was still unfinished at the estimated missed presentation.
These observations do not imply that changing the decision could
recover all 30 periods.

The active Vulkan surface reported mailbox mode. Android's
[BLAST buffer queue](https://android.googlesource.com/platform/frameworks/native/+/refs/tags/android-14.0.0_r25/libs/gui/BLASTBufferQueue.cpp#614)
forwards auto-refresh even for a normal non-shared producer.
[The newer AOSP fix](https://android.googlesource.com/platform/frameworks/native/+/58bca588b79f339a2ae26f4348b88ac93084e038/services/surfaceflinger/surfaceflinger_flags_new.aconfig#93)
addresses the same flag. Our [source experiment](../platform/pacific/android14/README.md)
only allows the redundant off-to-off case through this veto. The
trace cannot establish both boolean values. Runs 209 and 210 used the original SurfaceFlinger. Never force all unsignaled transactions through.

## Measured timing

The 1.5 ms lead in 209 reduced median pose age to 28.63 ms in the
split window, but p95 rose to 42.10 ms and the layer missed 17/5,020
periods. The first window missed 22/4,988. Seven of its 4,967 layer
rows had conflicting or missing native matches. They remain in the
full delivery count and break the exact timing chains. This trial
changed the three 3.5 ms build checks privately. Do not enable it.

Boot 210 kept the 3.5 ms lead, FIFO 2 on CPUs 0–1 for the SurfaceFlinger
leader, and nice −10 on CPUs 2–3 for PrismWarp across both windows.
Other tasks could use all four CPUs. The second launch replaced only
the guest runtime APK. It added [one absolute wake](../openxr/prism14/FRESH.md)
on eligible fresh pairs. A late arrival consumes the 1.25 ms allowance.
The producer keeps its schedule. The worker releases its lock and
rechecks queue ownership before reading the pose.

| Boot 210 on one Go | Control | Later sample |
| --- | ---: | ---: |
| Layer history | 69.39 s | 69.49 s |
| Confirmed displayed frames | 4,983 | 4,991 |
| Missed periods | 9/4,991 | 8/4,998 |
| Displayed pairs per second | 35.882 | 35.846 |
| Pairs unobserved inside matched range | 0 | 0 |
| Fresh pair gyro age, median / p95 | 31.297 / 33.284 ms | 30.369 / 31.476 ms |
| All tracked gyro ages, median / p95 | 31.301 / 35.210 ms | 30.872 / 32.086 ms |
| Worst tracked gyro age | 64.044 ms | 58.875 ms |
| Held poses / reused gyro timestamps | 3 / 68 | 4 / 59 |
| Pose lookup to presentation, median / p95 | 30.595 / 30.837 ms | 29.854 / 30.826 ms |
| Scene GPU time, median / p95 | 18.426 / 19.646 ms | 18.413 / 19.648 ms |
| Warp thread CPU service, share of one core | 12.6% | 12.3% |
| SurfaceFlinger leader, share of one core | 21.0% | 21.5% |

The [packet probe](../openxr/prism14/PACKET.md) captured the timestamp
of the gyro packet actually used. The table excludes held poses from
the tracked sample distributions. Frame times end at the Android layer
presentation timestamp, before the optical scanout measurement we would
need for motion-to-photon. CPU shares use observed execution between
paired switches in the middle 59 seconds and cover only those threads.
The count of additional waits was 2,604 across the second launch's
80 logged one-second windows, including activity outside the table.
A scheduled wait need not generate an extra wake if already late.

The second run had six auto-refresh rejections at missed commits and
the first had eight. Across both boots, 44 of 44 traced pending gaps
coincided with this single-bit rejection. Forty-two preceded a new
pair. These observations identify the first gate encountered. Other
checks could still reject the transaction. Both captures in each
window passed the per-eye and center movement checks. Both temporary
boots returned to Android 7.1.1 with matching slot digests.

There is one ordered comparison. A single missing period separates the
results. Changes in temperature, warm-up or monitor load could matter.
Keep the later sample opt-in until reversed runs and a sustained mix of
geometry, audio, controllers and changing head motion reproduce the result.

## Application headroom

The warp took about 2.1 ms of GPU work per scan in the previous
split trial. At the measured 35.96 pairs/s a scene and two warps
therefore take about 22.6 ms of a 27.8 ms pair interval. The remaining
5.2 ms is a gross estimate before scheduling, queue waits and other
GPU activity. A single 18.4 ms scene batch already spans more than one
scan. For an interactive rhythm game, sample inputs at their timestamps
and update simulation independently of scene cadence. Rotational warp
cannot update a moving controller or the game's simulation.

The new wake changes no rendering passes, framebuffers or copies. During
the separate eight-second counter windows, GMEM read events were 57.787
million/s in both runs and writes were 62.906 and 62.925 million/s.
These are event rates, not external memory bandwidth. A direct DRAM
measurement and game workload are still missing. Prefer profiling
shorter scene submissions with a complete prior pair available for
warp, while checking for tile stores and reloads at each new boundary.
Changing application submissions requires renderer cooperation and
explicit synchronization. Do not revoke access to a live Vulkan queue.

## What to backport

[Utilization clamping](https://docs.kernel.org/scheduler/sched-util-clamp.html)
needs a scheduler and frequency selection path that consumes the result.
The temporary kernel boots HMP with the interactive governor on both
policies. The kernel reported that schedtune disabled itself. The
guest reported no value for `ro.surface_flinger.uclamp.min` before
SurfaceFlinger started. Enabling only an ABI would leave all three
problems unresolved.

1. Fix the guest controller map. The recovery cgroup layout does not
   provide the CPU and cpuset paths expected by Android task profiles.
   Verify actual group joins and masks while preserving the existing
   per-UID hierarchy. This is independent of a per-task clamp.
2. Bring up the dormant schedutil governor as an optional control. Its
   arm64 object compiled and its 56 undefined symbol names matched the
   kernel symbol map. There is no linked or booted governor build yet.
   This 4.4 implementation uses a high-priority worker to change policy.
   Measure that overhead against the existing interactive path.
3. Backport the extended scheduler attributes, flags and bounds, task
   state, runnable aggregation and migration accounting. Test the
   decisions in the active HMP or replacement scheduler and governor.
   Validate idle, RT, fork and hotplug behavior. Keep thermal caps intact.
   Apply any floor only to measured critical work and compare tails,
   power, thermal throttling and application CPU time.
4. Treat Android's vendor latency-sensitive cgroup profile separately.
   It is not the standard min/max interface.

## Home

The guest package query resolved HOME to the Lineage Quickstep launcher
and Settings FallbackHome. [Prism Home](../openxr/prism14/home/README.md)
was installed as a launchable activity. It is not the default Android
HOME handler. Keep the lightweight calibrated stereo UI and integrate
with the Android package manager for app discovery. Use the stock home
for recovery. An optional HOME role belongs in a separate change after
testing system-key return and crash recovery. The public
[AOSP manifest](https://android.googlesource.com/platform/manifest/+/refs/heads/main/default.xml)
lists Launcher3. We found no standalone Android XR headset home there.
