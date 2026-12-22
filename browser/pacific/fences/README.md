# Timing Chromium and Adreno work on the same clock

Use the activity lab and a disposable Chrome profile only. Enable
`--profile-fences` instead of the display profiler. The reader mounts
tracefs on the RAM guest, selects the monotonic clock, and samples
thermal and battery mitigation events for the boot. Its private output
is capped at about 24 MiB or 3900 iterations. It makes no change to
thermal limits or the performance event policy.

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
