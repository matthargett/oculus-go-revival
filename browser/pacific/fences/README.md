# Timing Chromium and Adreno work on the same clock

Use the activity lab and a disposable Chrome profile only. Enable
`--profile-fences` instead of the display profiler. The reader mounts
tracefs on the RAM guest, selects the monotonic clock, and samples
thermal and battery mitigation events for the boot. Its private output
is capped at about 24 MiB or 3900 iterations. It makes no change to
thermal limits or the performance event policy.

The optional [WebXR wakeup trial](../../../platform/pacific/linux44/wake-idle/README.md)
uses this same worker to compare scheduler hints. Enabling fence capture alone
leaves all thread settings unchanged.

Follow the [loopback sample setup](../samples/AUTOMATION.md). Arm GPU
events in the recovery shell before activating the benchmark.

```sh
adb -s PACIFICRAM shell touch /data/local/tmp/apptest/trace-gpu
```

During the first measurement window, after five seconds of warmup,
record a 5.5 second Chrome trace with Node 22.4 or later. Keep the
browser open until tracing completes. Clear the trigger even if the
browser request fails. Store the reports privately because Chrome can
include browsing information.

```sh
umask 077
node capture.mjs chrome.jsonl
adb -s PACIFICRAM shell rm -f /data/local/tmp/apptest/trace-gpu
sleep 1
adb -s PACIFICRAM exec-out cat /data/pacific-pulse > kernel.txt
python3 fence_report.py chrome.jsonl kernel.txt
python3 -B -m unittest test_report
```

Use one active XR client during the interval. Pair async token spans
by process and local ID. Ignore incomplete tokens at capture edges.
The arrays show median, p95 and maximum. Durations use milliseconds.
The CPU spans for WebGPU commands can be nested inside other events.
The token covers handoff to a GPU fence. The following server wait
can return before the GPU reaches the fence.

KGSL times from queue to hardware submission include dependency waits.
Submission to retirement also includes work ahead of this batch and
the driver's notification delay. Use the GPU start and retire ticks
at 19.2 MHz for the execution interval. The per-token totals divide
all batches retired during the trace window by completed tokens. They
do not assign a particular Vulkan submission to a particular eye or
token. Compare with SurfaceFlinger history separately. Do not add
overlapping CPU, GPU and fence intervals.

## Measure a pending merged fence

KGSL records syncpoint registration and expiry separately from command
submission. Within a context, require a MergeFD registration, a sync-only
queue entry (timestamp ID zero), then the payload. Require one matching
expiry and a unique name over the capture. Skip incomplete or ambiguous
sequences. A merged fence may include more than one dependency.

The resulting merged_fences subset counts only matched payloads.
queued_pending_ms measures the part of queue-to-submit before that
dependency expired, with zero for an already signaled fence.
after_dependency_ms measures the remainder, which can include scheduling
and other dependencies. Both use the same cohorts. Their quantiles do
not add. A timestamp from the Chrome wait call alone cannot distinguish
these cases.

## Separate browser delay and GPU preemption

Run `python3 flow.py chrome.jsonl kernel.log` on the same inputs as
`fence_report.py`. Run `python3 -m unittest test_report test_flow` here.
The additional flow report partitions consecutive xrWaitFrame starts
on one render thread. Each complete cycle must contain one input,
viewer pose and frame send, a matching async token pair, then
xrEndFrame. The eight intervals are disjoint. Compare their means
to attribute changes in average cycle time. When a single
requestAnimationFrame callback fits entirely between frame send and
token registration, the report also splits that interval at the
callback. This is temporal containment, not a renderer-specific ID.

The `thread_costs` table includes only whole Chrome spans that have
thread CPU durations between the first and last xrWaitFrame starts.
All values use the full candidate cycle count as denominator. Compare
the same named span and thread across runs. The difference between
elapsed and CPU time includes blocking and scheduling delays. Some
events contain others, so avoid adding costs across event names.

The hardware report groups completed KGSL batches by context, priority
and ring. On the Go an interval on ring 2 can include work at a higher
priority on ring 1. To count this overlap the higher-priority batch must
retire during the outer batch's submit-to-retire interval and its entire
hardware interval must be inside the outer one. An idle GPU can restart
its tick count. Comparing hardware ticks alone can therefore match
unrelated work from another time. Intersecting inner intervals count
once. The residual can still include context switching and unobserved
stalls. It does not measure exclusive shader time. The GPU report uses
the completed token cohort from the fence analysis, which can differ
from the number of complete frame starts in the browser report.

## CPU scheduling

Build runqueue.c with the arm64 Android API 25 NDK compiler and dynamic
libc. Use the existing RAM guest shell to run it during the browser test.
It reads Linux schedstat and nice for Chrome, the sample server, Monado
and SurfaceFlinger approximately once per second. Sampling stops at
305 seconds of uptime or after 170 observations. Redirect stdout to a
private file on the host. This is a one-off laboratory probe. Keep raw
task names and process IDs out of published reports.

Run `python3 runqueue.py samples.txt 241 255` with the window of interest
in monotonic seconds. Keep complete adjacent observations only. Divide
runnable ms/s by matching frame throughput for a per-frame estimate.
Do not add costs across concurrent tasks. A thread can be runnable while
a different critical thread works. This cannot measure time asleep on a
GPU fence or establish that all observed delay is recoverable.
