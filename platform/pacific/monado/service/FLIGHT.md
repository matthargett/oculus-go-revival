# Locate a timewarp inside KGSL

The [CPU placement trial](WARP-CPUS.md) left 19 missed intervals with
a large submit-to-acquire residual. A host submission can return before
the hardware starts. A retiring interrupt can also arrive after the
buffer's acquire fence. The three Adreno batch events let us distinguish
those cases during another run.

## Collect and analyze

Add `--profile-fences --profile-sf-leader --profile-leader-kgsl` to the
activity guest build with the same Monado [stage instrumentation](STAGES.md).
Use the existing deadline trial switch. The marker enables the two
filtered [SF leader events](LEADER.md) and only KGSL batch queue,
submission and retirement. Do not enable a second trace reader.
The combined profile ignores the separate trace-gpu marker.

The guest keeps task names, command flags, fence names and callback
addresses out of the combined trace. It retains numeric IDs for exact
joins. The output ceiling stays at 24 MiB with space reserved for
control messages. Wait for the timed interval to close before pulling
the pulse. A full trace, lost events or a malformed record invalidate
the batch join. Compare coverage and thermals with the control. The
trace itself can perturb the workload.

```sh
python3 -B flight.py LOG TIMELINE PULSE
python3 -B leader.py LOG TIMELINE PULSE
python3 -B -m unittest test_flight test_leader
(cd ../../linux44 && python3 -B -m unittest test_display_profile test_compact)
```

## Numeric rows

```
KQ mono_s context sequence priority issuer_tid queued_depth
KS mono_s context sequence priority ring_ticks local_us ring_id inflight
KR mono_s context sequence priority start_ticks stop_ticks ring_id recovered
```

The dispatcher's local clock is logged as seconds and **unpadded**
microseconds. The encoder converts it to integer microseconds, so
`172.935` becomes 172000935. This does not apply to the ftrace timestamp.

Join by context, sequence and priority, excluding zero-sequence
dependencies. The driver can reuse a context ID and sequence after
teardown. A new priority distinguishes the observed reuse on 289.
Reject duplicate markers. Exclude partial, recovered or inconsistent
batches. The identifying queue event must fall within the measured
host Vulkan submission bracket, allowing one microsecond for ftrace
resolution. One issuer and context pair must cover at least 80% of
instrumented calls and receive more than twice the support of its
nearest competitor. Omit ambiguous multi-batch calls. Report every
unmatched first delay. Never assume a fixed context number.

## Interpret the terms

Six signed values in nanoseconds sum exactly to the acquisition time
minus the W submit marker and the compositor GPU timestamps.

| Term | Measured interval |
|---|---|
| before_kgsl | Submit marker to kernel queue event |
| dispatch | Queue event to submitted tracepoint |
| ring | Hardware ring sample to GPU start at 19.2 MHz |
| batch_minus_warp | Hardware start to stop, less the Vulkan timestamp pair |
| retirement_residual | Submitted to retired tracepoint, less ring and hardware duration |
| acquire_minus_retire | Signed time from retirement tracepoint to fence signal |

The ring snapshot precedes the submitted tracepoint. A negative
retirement residual is possible. Dispatch can include deferred
dependencies. GPU elapsed time can include preemption. An overlap
counts intervals from other batches that intersect the ring wait,
using a union to prevent double counting. Producer overlap requires a
matching client TID. Reject cross-clock joins when the changes in paired
local time and hardware ticks disagree by more than 100 µs. This is a
consistency check, not a signal that individual GPU instructions ran
throughout the overlapping interval.

## Two-minute trial 289

This [early-begin trial](PREBEGIN.md) used 5.7 MiB of pulse data.
All 8,619 calls with a Z record matched a single KGSL batch, including
the first delay in all 42 long display intervals. Three ordinary
displays had no Z. Four unmatched partial batches and 17,341
zero-sequence rows were excluded. There were no ambiguous overlap
clocks for the analyzed calls.

Twenty-four delays had an unusually large submit-to-acquire residual.
The largest increase above ordinary medians was in dispatch on 14,
in ring wait on 9 and in the retirement residual on 1.

| Median, ms | 8,537 ordinary | 24 residual |
|---|---:|---:|
| Submit marker to KGSL | 0.059 | 0.061 |
| KGSL queued to submitted | 0.165 | 1.698 |
| Ring timestamp to GPU start | 0.083 | 1.497 |
| Batch duration less warp | 0.009 | 0.009 |
| Retirement residual | 0.024 | 0.076 |
| Acquire minus retirement | 0.058 | 0.060 |

In 21 of those 24 delays the client producer's GPU interval overlapped
the wait for warp execution, compared with 182 of 8,537 ordinary
displays. Median overlap across the 24 was 1.484 ms. In all 21 cases
the client entered KGSL first on priority 8, ring 2. In 17 cases the
driver submitted that batch just 29–75 µs before the priority 4, ring
1 timewarp. This suggests testing whether delaying a small subset of
client submissions lets timewarp enter the queue first. Removing the
measured overlap alone would cover the negative margin in only two
cases. Dispatch also needs to improve. These records do not identify
the driver lock or dependency that delayed submission.

Seventeen buffers met their own target edge. Four of those targets
were one period after the preceding presentation. Three followed
skipped slots, including the overrun in early preparation. The fourth
followed a dropped warp and an unusually early presentation. Judge
SF scheduling using the remaining 13 that were also acquired before
the previous display fence.

| SF leader during one target period | 8,531 ordinary windows | 13 ready by previous display |
|---|---:|---:|
| Median runnable delay including preemption, ms | 0.601 | 8.685 |
| More than 5 ms runnable delay | 377 | 10 |
| Slept the entire period | 0 | 3 |
| Ran at requested policy below 400 MHz | 171 | 7 |

All 13 have complete scheduler state coverage. The three full sleeps
ended with a dropped buffer. They warrant tracing the vsync and SF
wake source separately. The ten runnable delays warrant a placement
trial, especially for SF on a low-frequency cluster. The final one of
the 42 gaps was dominated by Monado wake to pose.
