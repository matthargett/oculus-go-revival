# Give timewarp the earlier queue slot

The [two-minute KGSL trace](../../platform/pacific/monado/service/FLIGHT.md)
found a short Vulkan producer entering the kernel just before the higher
priority Monado timewarp on 21 delayed intervals. Changing the priority
of a pending batch alone cannot undo a submission that already started.
This experiment varies only the time of the producer's Vulkan submit.
Both eye images, poses, predicted display times, semaphores and fences
follow the existing paths.

## Measure first

From the Monado service directory run the following on a DirectAHB
mode 6 timing trace with stage logging and combined SF and KGSL tracing.

```sh
python3 -B producer.py LOG TIMELINE PULSE
python3 -B -m unittest test_producer
```

The analyzer restricts producer calls to complete image wait to release
pairs on a single thread, with exactly one matching KGSL batch. A
collision is a client batch whose GPU interval intersects the ring
wait on a first delay dominated by submission-to-acquisition time less
the GPU timestamps. It is an overlap in elapsed hardware time. The
client may itself be preempted.

In run 289 all 21 such batches were the first inflight batch at their
submitted event. Of 8,358 identifiable producer intervals, the medians
were as follows.

| Interval, ms | 21 collisions | 8,337 other |
|---|---:|---:|
| Producer wall | 5.472 | 1.569 |
| Producer thread CPU | 1.645 | 1.293 |
| KGSL queued to submitted | 2.772 | 0.164 |

When both tracepoints fall inside the producer interval, subtract
the entire producer CPU duration from the dispatch duration. Even
this conservative estimate exceeded 1 ms on 12 of 21 collisions and
78 of 8,253 other intervals. Eighty-four other submissions reached the
driver's submitted event after the client started releasing the image.
This analysis cannot distinguish a blocked issuer, descheduling or
asynchronous work on a different thread.

In the guest kernel's `drivers/gpu/msm/adreno_dispatch.c`,
`_adreno_dispatcher_issuecmds` picks the next pending context between
calls to `dispatcher_context_sendcmds`. The dispatcher mutex serializes
that work. Submission also takes the device mutex and can wake the GPU
on the first batch. The trace does not isolate time in each operation.

## Run the experiment

Use the [normal build and guest setup](README.md) with

```sh
c++ -std=c++17 -Wall -Wextra -Werror test_guard.cpp -o /tmp/test-guard
/tmp/test-guard
PACIFIC_SUBMIT_GUARD=1 bash build.sh "$OUT"
```

Change only the test APK. Use the same timing arguments and controls
as the 72 Hz reference. Check the timed run with the normal image,
fence and display-history audits and add `--guarded` to producer.py.
The analysis requires one matching producer queue event within each
delayed submit and reports how often the warp entered the kernel and
was dispatched first. Examine missed slots, fresh source rate, pose
age and thermal limits before enabling any policy.

The default build, GLES producer and inspection mode have no timing
guard. In the timed Vulkan run, convert the app's predicted display
time with `XR_KHR_convert_timespec_time`. Skip the guard if that fails
or the period falls outside 13.6–14.2 ms. Once the warmup completes,
check the remaining lead immediately before queue submission. At
6.0–8.1 ms of lead, sleep once until 5.8 ms remain. This requests
0.2–2.3 ms. It never retries on interruption. Wakeup can be later.
The target is specific to this runtime's predicted display time.
Do not treat the 5.8 ms value as a physical panel timestamp.

Before applying the guard, run 289 provided 8,355 predictions joined
to a single producer batch. Using the kernel queue event as a proxy
for the decision instant flagged 303 batches including 17 of the
21 collisions. Moving the decision back 200 µs flagged 261 including
16 collisions. These are retrospective estimates on the tuning run.
A new measurement must test whether the producer's queue order, app
throughput and display cadence actually improve.

## Two-minute comparison

The same Go ran DirectAHB with the early-begin compositor, CPUs 0–1
for its render loop, GPU deadline policy, four ordinary observers and
combined scheduler and KGSL tracing. Only the guarded test APK changed.
This is a native transport workload. It does not measure browser scene
throughput or verify the image by readback.

| Metric | 289 baseline | 292 guard |
|---|---:|---:|
| Covered display time, s | 119.461 | 119.044 |
| Missed scans | 42 | 20 |
| Unpresented warps / skipped slots | 39 / 3 | 19 / 1 |
| Presents / fresh sources per s | 71.57 / 69.39 | 71.76 / 69.55 |
| Pose to present median / p95, ms | 21.502 / 21.590 | 21.505 / 21.593 |
| First delays dominated by submit-to-acquire residual | 24 | 6 |
| Producer overlap in these residuals | 21 | 4 |
| Producer overlap on 8,537 ordinary joined calls | 182 | 25 |
| TSENS median / peak, °C | 57.9 / 60.8 | 57.6 / 61.1 |

Run 292 had 8,498 total frames including warmup, 16,996 fence
transfers, zero reuse stalls and no sampled power limit. The guarded
interval covered 8,367 frames, with 306 deferrals and zero reported
errors. All three saved log copies contained the same 305 detail rows.
Strict mode rejects the absent record. To reproduce the partial audit
from the Monado service directory use

```sh
python3 -B producer.py LOG TIMELINE PULSE --guarded --allow-partial
python3 -B stages.py LOG TIMELINE --pulse PULSE --allow-missing-shown
python3 -B prebegin.py LOG --allow-partial
python3 -B flight.py LOG TIMELINE PULSE
python3 -B leader.py LOG TIMELINE PULSE
```

Every retained hold matched exactly one distinct KGSL producer batch.
In 285 of 305 the warp entered KGSL between the decision and producer
queueing and was also dispatched first. The full-run count is therefore
285–286 of 306. Requested sleep was 1.716 ms median, 2.260 ms p95.
Elapsed time was 2.146 ms median, 3.704 ms p95 and 6.522 ms maximum.
The retained waits totaled 669.49 ms. No value is assigned to the
missing row.

Nine warp IDs were missing inside the timed interval. Eighteen of
8,560 adjacent SF intervals therefore lacked an endpoint match. None
of these were long intervals. Five ordinary displayed warps lacked Z.
All 8,614 instrumented Monado submissions, including all 20 first
delays, matched KGSL. The separate early-begin audit excluded 28
incomplete joins from 8,619 active rows. The producer audit matched
8,360 wait-to-release intervals and 8,358 predictions. These analyses
use different records and denominators.

Ten delayed buffers were acquired by the preceding display fence.
SF was runnable for more than 5 ms in nine of their target periods.
One delay was dominated by wake to pose, two by pose to submit and
six by the submission residual. A final delay at ID 184 exceeded the
one-period bound for target attribution. Its measured pose-to-submit
time was 15.820 ms, with 15.386 ms wall and 0.329 ms CPU in command
end alone. The audit leaves the target unclassified.

The four remaining collisions had producer dispatch durations of
8.909, 7.031, 5.758 and 5.023 ms. The paired GPU clock sample split
these into two delays mostly before the sample and two mostly after.
Producer CPU time could not explain at least 3.408 ms of each.
Three of the four already entered KGSL with over 9 ms of display lead.
Widening the hold window would delay many more producers. Next trace
the issuing thread and the dispatcher while those long submissions
are in progress. Keep the guard opt-in until the effect replicates
across workloads.
