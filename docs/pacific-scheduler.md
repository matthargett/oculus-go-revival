# Why the Go missed a warp

[Follow the newer latch decisions and gyro measurements](pacific-pose.md).

SurfaceFlinger could miss a refresh even with a ready buffer. The previously
tested service limit let some display threads enter real-time scheduling but
left the main thread under the ordinary scheduler. In a paired test, directly
setting **only the verified SurfaceFlinger leader** to FIFO priority 2 cut
its p95 runnable delay from 591 to 30 µs. That removed the severe main-thread
delays in this sample. Five of the six remaining misses had a pending
acquire fence.

The most effective CPU changes were to set the display thread's actual
policy and to keep it off the CPU running the warp. In a second test with
FIFO 2 in both windows, splitting CPU placement reduced individual warp
waits of at least 5 ms from 37 to one. Full-window misses fell from
10 to six. This workload still missed refresh deadlines. The measurements
do not establish a reduction in motion-to-photon latency.

[Run the bounded priority experiment](../platform/pacific/linux44/PROFILE-SF-FIFO.md)
or [decode fence timing](../openxr/prism14/FENCES.md). The scheduling and
handoff experiments are opt-in. The public trace harness has shorter windows
and fewer probes than this private lab.

## What ran

One Go, Linux 4.4.302 and Android 14 in RAM, Pixel A530 Vulkan 1.1.87,
guarded single-draw native multiview, 640×720 intermediate shading per eye,
1280×1440 resolved eyes, two eye buffers and the same Prism scene throughout.
The 13.9038 ms scan period gives 71.92 warp opportunities and 35.96 new
stereo pairs per second. Layer timestamps measure actual presentation
of this surface. A new warp of an existing pair counts. Neither a layer
timestamp nor a motion sample measures photons.

Each row below uses about 69 seconds of layer history. The scheduler column
covers a nested 61-second trace. It gives the total time the SurfaceFlinger
leader was runnable but off CPU during each measurable commit through its
present call. Only adjacent, unambiguous joins contribute to this column.
A gap can span several periods. The final column reports the number of
traced gaps with the eventual post already queued and its acquire fence
still unsignaled at the intervening commit. That checkpoint can precede
the actual latch decision. A missing or conflicting row breaks the chain.

| Boot | Window | Pairs/s | Layer misses | SF runnable p95 / max (ms) | Trace misses | Pending gaps |
| --- | --- | ---: | ---: | ---: | ---: | ---: |
| 201 | CFS −8 | 35.962 | 13/4,994 | 1.335 / 10.654 | 10/4,383 | 3 |
| 201 | CFS −16 | 35.961 | 12/4,993 | 0.526 / 11.575 | 11/4,386 | 8 |
| 202 | Longer handoff | 35.964 | 4/4,994 | 0.503 / 8.422 | 4/4,385 | 2 |
| 202 | Same, repeated | 35.965 | 15/4,979 | 0.575 / 9.949 | 14/4,389 | 10 |
| 203 | Early handoff | 35.961 | 11/4,999 | 0.582 / 7.118 | 11/4,385 | 7 |
| 203 | SF on 0–1 | 35.971 | 10/4,984 | 0.565 / 3.773 | 10/4,384 | 10 |
| 204 | CFS −16 | 35.961 | 12/4,998 | 0.591 / 7.944 | 10/4,387 | 7 |
| 204 | SF FIFO 2 | 35.964 | 6/4,986 | 0.030 / 0.178 | 6/4,386 | 5 |
| 205 | Publication guard | 35.881 | 12/5,014 | 0.625 / 11.235 | 12/4,387 | 8 |
| 205 | BMI threads on 0–1 | 35.898 | 12/4,970 | 0.954 / 3.764 | 12/4,392 | 11 |
| 206 | FIFO 2 on 0–1 | 35.875 | 10/4,990 | 0.038 / 0.547 | 8/4,391 | 6 |
| 206 | Also warp on 2–3 | 35.862 | 6/4,988 | 0.039 / 0.183 | 6/4,389 | 5 |
| 207 | FIFO 2, warp −10 | 35.811 | 18/4,969 | 0.030 / 0.466 | 16/4,382 | 13 |
| 207 | FIFO 2, warp −16 | 35.887 | 9/4,994 | 0.029 / 0.260 | 6/4,388 | 4 |
| 208 | 7.5 ms, SF on 0–1 | 35.951 | 6/4,979 | 0.039 / 0.237 | 5/4,387 | 4 |
| 208 | Also warp on 2–3 | 35.949 | 7/4,995 | 0.033 / 0.221 | 7/4,387 | 5 |

The baseline is the [guarded Vulkan replay](pacific-replay.md)
with the 3.5 ms anchored lead and live drain check. In 201 only the
second window used nice −16. Later tests used −16 on the leader before
any FIFO request. Boot 202 extended the handoff. Boot 203 added early
eligibility and the slow-present probe. Boot 204 kept that runtime
and expanded the scheduler probe. Boot 205 added the publication
guard and sensor timing. Boots 206 and 207 retained those changes
and widened the early window only for slow acquisitions. Boot 207
also raised the userspace IMU reader's ordinary priority to −14 in
both windows. CPU placement changes and FIFO policy were reset between
windows. Boot 208 repeated 206 with the phase change described below.
Runtime switches below are cumulative.

| Starting boot | Additional build switches |
| --- | --- |
| 201 | `PACIFIC_WARP_TICKETS=1` |
| 202 | `PACIFIC_WARP_GRACE=1` |
| 203 | `PACIFIC_WARP_EARLY=1` |
| 205 | `PACIFIC_PUBLISH_GUARD=1` |
| 206 | `PACIFIC_WARP_SLOW_GATE=1` |

Read rows within each boot together. These were sequential measurements
on one headset. Scene warm-up, temperature, changing trace overhead and
the order of the trials limit comparisons between boots. The CPU masks
constrain a named thread's placement. Other tasks can use those CPUs.

## Following a pending fence

1. Join the displayed layer by its acquire-ready timestamp, worker history,
   latch group and presentation time. An unmatched neighbor disqualifies
   the interval. Do not infer a missed deadline from an app FPS counter.
2. Find the worker batch in KGSL and inspect the preceding sequence in
   that context. Use the GPU's 19.2 MHz ticks for active time. Compare
   CPU timestamps only with monotonic timestamps from the same clock.
3. Split dispatcher retirement, fence callback entry and buffer readiness.
   In 202, the callback probe covered all 8,756 matched intervals. All
   12 pending gaps were still late at latchBuffers. Retirement to ready
   took **30–85 µs** in these gaps. Two worker batches waited 15.29 and
   18.40 ms before GPU execution. Callback entry to ready took 2 µs each.
   This rules out a slow callback for those gaps. Earlier uninstrumented
   12–13 ms tails remain unattributed. The probe associates a unique
   context and sequence, without proving file descriptor identity.
4. Follow the work ahead of the warp. In 201 one producer acquired the
   mutex 2.405 ms past target, timed out after 0.508 ms, and submitted
   first. The posting attempt began 9.937 ms past target. Extending the
   requested wait to 4 ms with a 5 ms absolute cutoff in 202 still left
   three proven timeout inversions with pending buffers. Timed waits
   can return after their timeout while reacquiring the mutex.
5. Trace the prior repeat. In 203, 42/45 and 46/49 first-eye mutex
   waits of at least 5 ms spent at least half their time inside the
   worker's present interval. Across 114 slow presents inside scheduler
   coverage, the worker spent about 499 ms runnable, 99 ms sleeping
   and 252 ms scheduled. The first replay generator skipped the submit
   marker. The decoder omits the two affected phases in 203. Moving the
   stamp to the common submission function yielded all 316 markers in 204.

The producer and warp still serialize their shared VkQueue. Allowing
concurrent access or ignoring unsignaled images would invalidate the test.
A slow repeat can now arm its successor before unlocking. The optional
early window covers 2.5 ms before target. A second experiment extends
this to 4.5 ms only after waiting at least 5 ms for the mutex.

## Catch-up after a stall

Pacing from the previous xrWaitFrame misses time blocked before publication.
In 201–203 eight of ten alternating producer/warp sequences with producer
enqueues less than 12 ms apart coincided with a gap. In 204 all five did.
A publication guard checks both the next app target and current time
against the preceding successful pair. With less than 10 ms of separation
it skips one app slot, leaving the warp clock running.

In 205 all 16 decisions joined to the next publication. No short cluster
remained. There was one gap in the 40 traced follow-up intervals and
12 missing periods in each full window. Submission rate fell to 35.88
and 35.90 pairs/s. This removes the measured burst at a cost in new
frames. The evidence does not support enabling it by default.

## Separating the two graphics threads

Boot 206 used FIFO 2 on CPUs 0–1 for SurfaceFlinger in both windows.
The second additionally confined PrismWarp to CPUs 2–3 at nice −10.
All four CPUs stayed available to other tasks. The middle 59 seconds
contained 50,778 target switch records with the expected CPUs and priorities.

| Over the trace | Warp on all CPUs | Warp on 2–3 |
| --- | ---: | ---: |
| Individual warp waits ≥5 ms | 37 | 1 |
| Total duration of those waits | 241.291 ms | 5.849 ms |
| SurfaceFlinger on that CPU during those waits | 121.517 ms | 0 ms |
| Ordinary sample-to-swap runnable p95 | 1.206 ms | 0.375 ms |
| Missing periods in exact trace | 8/4,391 | 6/4,389 |
| Missing periods in full layer window | 10/4,990 | 6/4,988 |
| p95 pose age | 30.698 ms | 30.855 ms |

The split removed the measured CPU contention but did not shorten p95
pose age. In five remaining gaps the worker posted 8.69–15.62 ms ahead
of the skipped commit. The image was ready 0.30–3.79 ms after latchBuffers
entry. At the other gap, the main thread slept 6.22 ms of a 9.07 ms
commit. A dump overlapped that commit. Its runnable time was only 16 µs.
No additional priority increase would make a sleeping thread runnable.

The slow-acquire window also changed queue order. In 203–205, 68/73
comparable cases had a known order and every one put the producer first.
In 206, nine of eleven had known order and all nine put the warp first.
The requested wait was capped at 5.5 ms. An observed yield including
reacquisition still reached 13.18 ms. The app and warp workloads must
be measured together. These are small, selected cohorts.

### What the five late images waited for

The [pending buffer check](../openxr/prism14/FENCES.md#which-pending-buffers-waited-for-scene-work)
also requires a latchBuffers marker, no earlier ready or unknown post at
commit and a contiguous producer batch on the same queue. All five cases
in the split window qualified. Four sampled the scene ahead of them. One
warped the previous pair while the GPU rendered the next one.

| Phase for those five images | Min | Median | Max |
| --- | ---: | ---: | ---: |
| Scene GPU work | 18.004 ms | 18.544 ms | 19.788 ms |
| Warp queued before GPU start | 15.352 ms | 15.994 ms | 17.434 ms |
| Overlap of that wait with scene GPU work | 15.350 ms | 15.993 ms | 17.433 ms |
| Warp GPU work | 2.079 ms | 2.125 ms | 2.207 ms |
| Retirement marker to acquire ready | 31 µs | 65 µs | 79 µs |
| Acquire ready after latchBuffers entry | 0.299 ms | 2.583 ms | 3.786 ms |

The overlap is part of the wait. Do not add the two rows. The queue
gave the warp very little chance to recover once the scene went first.
A faster callback alone would have saved at most 79 µs on these frames.
The same check on an earlier Dawn Vulkan run found 123 pending gaps,
120 still pending at latchBuffers, and 72 with complete evidence after
excluding possible earlier alternatives. Ten of those 72 waited on the
next scene. These are different workloads and separate boots.

## Raising the warp worker's ordinary priority

Boot 207 left both threads free to migrate. The leader stayed at FIFO 2.
Raising PrismWarp from nice −10 to −16 reduced its waits of at least
5 ms from 23 to five, or 153.5 to 28.8 ms total. Its ordinary runnable
p95 between sample and swap fell from 2.293 to 0.906 ms. Both remaining
gaps between consecutive commits overlapped dumps. The other four had
a pending buffer, with only two qualifying for the strict overlap test.

The IMU reader ran at nice −14 in both windows, verified on the device.
Across the two windows the median per-second p99 gyro delivery age was
2.45 and 2.70 ms, down from 5.70 and 5.20 ms in 206. Maximum ages fell
from 24.90 and 24.45 ms to 9.83 and 15.13 ms. The per-second p99 uses
100 µs bins. Other scheduling changes and heat varied between boots.
The p95 age of poses at display remained above 30 ms.

Across 206 and 207, 20 of 25 slow first-eye acquisitions inside the
new eligibility window had a verified order. Nineteen put the worker
first and presented normally at that post. One put the producer first
and missed. It began 4.437 ms early, yielded for 5.671 ms, and queued
1.546 ms after the target. The worker queued 2.943 ms after the target.
Counting timeouts would have suggested 18 failures. All 55 publication
guard decisions across 205–207 joined to a subsequent publication.
There were no more sub-12 ms bursts. Five losses in 158 covered scans
following those decisions still used the previously published pair.

## Moving the queue earlier

The largest late arrival in the split run was 3.786 ms. Boot 208 moved
the app and warp grid 4 ms earlier, keeping the offset between them.
The RAM image digest matched 206. Only the runtime APK changed. Both
windows used the 206 scheduling sequence, including the original reader
priority. This private trial substituted 7500 for 3500 in the runtime
build's three lead checks and set `PACIFIC_GRID_LEAD_US=7500`.

With the worker free to migrate, the earlier schedule missed 6/4,979
periods against 10/4,990 in 206. With split placement it missed
7/4,995 against 6/4,988. Split p95 pose age increased from 30.855
to 34.833 ms. Keep the shorter 3.5 ms lead.

In the first window, all four pending warps sampled the pose 4.50–12.96 ms
after their scheduled start. Each scene queued 2.465–5.482 ms after that
start and got onto the GPU ahead of the warp. In the split window,
five posts were pending at intervening commits. Two had an earlier ready
post, leaving three with complete evidence. In two of those three, the
scene entered the KGSL queue 5.62 and 7.42 ms after the warp target. That
warp sampled at 7.93 and 8.41 ms past target respectively. The third
had only 8.66 ms from pose to the intervening commit. A fixed advance
changes the age of every pose and cannot enforce queue order or guarantee
a full extra 4 ms of slack at every commit.

Separating the CPUs in 208 reduced long worker waits from five to zero.
It therefore reproduced the scheduling effect without reproducing the
direction of the change in total misses. No attempt disabled acquire
fences, replaced the driver or changed boot partitions.

## What to keep

For the next latency trials, keep FIFO 2 on the verified leader, separate
the warp and display CPUs and leave the sensor IRQ threads alone. Test
the producer admission decision against the actual time the app can
enqueue its next batch. A request for the queue several milliseconds
earlier can become stale while reacquiring the mutex. Recheck before
granting the queue, never while the application already owns it. Include
a control with the layer polling disabled. Keep these experiments out of
the default install until the change repeats in longer independent runs.

## Where CPU time went

An outgoing sched_switch gives only the first successor. Reconstruct
service from a matching switch in and out on the same CPU, splitting
runnable intervals across migrations. Classify only observed time.
Unmatched endpoints, hard IRQs and tasks outside the filters prevent
complete accounting. A scheduling overlap alone does not establish
which workload would have run in the other task's absence.

* In 203 unrestricted, the three long waits next to a gap totalled
  18.518 ms. The BMI055 gyro and accelerometer threads ran on the
  affected CPUs for 8.606 ms. Their hard IRQs arrived on CPU 0 but
  their threads could run on CPU 3. Restricting SurfaceFlinger to
  CPUs 0–1 removed the ≥5 ms waits in that window. Ten gaps remained.
* In 205 only the threaded sensor handlers moved to CPUs 0–1. All
  52,971 observed handler intervals in the second trace respected the
  mask. The worst compositor delay fell while p95 increased. Timewarp
  waits ≥5 ms grew from 42 to 56. Handler residency during those
  waits rose from 12.3 to 53.8 ms. Both masks were restored. Leave
  the sensor threads unrestricted.
* A high-priority task initially classified as unknown was the SPI
  worker. In the first 206 window it accounted for 9,521 of 9,881
  observed priority-zero non-IRQ spans. It occupied only 3.14 ms
  during the warp worker's 241.29 ms of long waits, compared with
  121.52 ms for SurfaceFlinger. Counting switches alone would have
  overstated its importance. The kernel's SPI pump and IRQ priorities
  were left intact.
* The monitor itself can affect the result. In 203–207 a paired
  dumpsys execution overlapped the scan after a presentation in
  14/97 gap intervals and 1,980/43,681 ordinary intervals. The
  command arguments were not collected.
  This association does not prove the dump caused a miss.

## What transfers from AOSP and Android XR

[Android 14's SurfaceFlinger](https://android.googlesource.com/platform/frameworks/native/+/refs/heads/android14-qpr3-release/services/surfaceflinger/SurfaceFlinger.cpp#7695)
and the [Android 17 QPR2 implementation](https://android.googlesource.com/platform/frameworks/native/+/refs/heads/android17-qpr2-release/services/surfaceflinger/SurfaceFlinger.cpp#8740)
both contain a FIFO-2 main-thread path. The newer code checks a disable
flag. [Startup](https://android.googlesource.com/platform/frameworks/native/+/refs/heads/android17-qpr2-release/services/surfaceflinger/main_surfaceflinger.cpp#73)
also handles Binder transaction priority and minimum utilization separately.
The tested 4.4 kernel has schedtune but no corresponding utilization
clamp. No attempt was made to force the CPU frequency through thermal
limits. Verify the effective policy of the actual critical thread.
Raising a service limit alone previously left that leader on CFS.

[Android XR lists thread roles and performance metrics](https://developer.android.com/develop/xr/openxr/extensions)
through XR_KHR_android_thread_settings and XR_ANDROID_performance_metrics.
These are useful interfaces for separating application rendering, timewarp
and display work. Advertising an extension requires implementing its
semantics. This experiment changes no advertised OpenXR support.
Application spacewarp also needs additional frame data and is distinct
from our rotational pose correction.

Keep [AOSP's conditional single-layer latch](https://source.android.com/docs/core/graphics/unsignaled-buffer-latch)
as a reference. An eligible single-buffer transaction can sometimes
be latched before the producer finishes. A layer timestamp cannot tell
us every eligibility condition. Forcing all pending transactions through
would leave the compositor exposed to unfinished work.

## Rechecking the results

See [the replay protocol](pacific-replay.md#reproduce-the-comparison)
for the display, stereo and counter checks. At each step verify actual
policy, both masks where relevant, per-CPU trace loss, the counter lease,
and restoration. Record the layer's presentation stream separately
from exact trace joins. The private collector adds compact scheduler
and KGSL callback records. Public tools can read the optional fields
when present. Do not publish personal calibration, device images or
raw process traces.

All 16 windows passed the stereo and central motion checks on paired
framebuffer captures. Each GPU counter sample held its lease. The headset
returned to Android 7.1.1 after each of eight temporary boots. Both slot
hashes matched their original values each time. No through-lens or
instrumented motion-to-photon check was performed.
