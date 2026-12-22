# Where does the GPU queue run dry inside Dawn?

Use the paired, monotonic traces from README.md including
`disabled-by-default-gpu.dawn`. The KGSL trace needs to cover the
whole Chrome trace. Do not publish the raw logs.

```sh
python3 -m unittest test_dawn_submit
python3 dawn_submit.py chrome.jsonl kernel.kgsl > summary.json
```

The `dawn` section groups complete CrGpuMain HandleDawnCommands spans
by wire payload size and count of nonzero KGSL queue events on that
same thread. These sizes do not identify API calls. The zero-based
`before_N` windows extend from the preceding queue event to the current
one, beginning at call entry for N=0. The tail ends at call return.
`no_submitted` excludes the union of all contexts' submitted-to-retired
intervals, including the compositor. This measures gaps in observed
KGSL coverage. It is not a hardware utilization counter. The driver may
retire late and other GPU clients can run concurrently.

Each CPU lower bound charges the call's entire off-thread duration
to the one window being examined. It does not localize CPU execution
to the uncovered part of that window. The batch elapsed times use
19.2 MHz start-to-retire ticks and can include preemption. All reported
durations are milliseconds. Do not add overlapping metrics.

In one traced Android 14 input selection session, 249 of 250 queue
events landed inside complete Dawn calls. All 68 2520-byte calls
queued two batches with median elapsed times of 0.074 and 18.926 ms.
The inter-queue window averaged 8.254 ms, with at least 4.834 ms of
thread CPU on average. There was no submitted work for 288.501 ms
between the queues, 82% of the 352.211 ms uncovered inside these calls.
The 83 848-byte calls had no uncovered time. Trace overhead affects all
of these values. The two queues in one span need not be two JavaScript
submissions. To test CPU overlap, compare against the split stereo
control in ../samples/GPU-PASSES.md. Measure throughput separately
without tracing.

## Does perfect CPU overlap suffice?

Pick the compositor context by thread, priority, ring and observed
cadence in `flow.py`. Context numbers and payload sizes change across
boots and builds. In the unsplit paired capture the compositor used
context 22. Set `--draw-bytes` and `--extra-bytes` to the repeating
two-queue and single-queue call sizes in `dawn_submit.py` for your trace.

```sh
python3 -m unittest test_dawn_submit test_dawn_budget
for trim in 0 700 2000
do
    python3 dawn_budget.py chrome.jsonl kernel.kgsl --warp-context 22 \
        --trim-ms "$trim" --hz 72 --fps 37 --draw-bytes 2520 --extra-bytes 848
done
```

A batch belongs to the window containing its queue time. Use elapsed
GPU ticks at 19.2 MHz. Subtract the union of higher-priority compositor
intervals only if nested on GPU ticks and retired during the outer
submission on the CPU clock. Partial overlaps and unseen preemption
can still bias this estimate high. Require valid ticks and no lost events.
Discard the trace for this model if the identified warp cadence differs
substantially from the target, the application uses multiple XR submits
per frame or another context accounts for significant work.

The representative model uses one common draw pair, one extra Dawn
batch and one OpenXR render-loop batch per frame. It omits other
GPU-main queue events. The all-per-XR check instead sums *all* GPU-main
and XR workload and divides by the count of XR batches. Both assume
a serialized GPU with perfect CPU overlap, no idle gaps and no extra
thermal cost. Multiply mean warp time by 72, subtract from 1,000 ms
and divide by 37 for the app budget. Divide the same remaining time
by mean per-frame app work for the modeled rate. This is a sensitivity
analysis of a traced run, not a hardware speed limit or achieved fps.

| Start offset | Mean warp ms | App budget ms | Modeled app ms | Modeled fps | All-per-XR fps |
| --- | ---: | ---: | ---: | ---: | ---: |
| 0 ms | 4.053 | 19.139 | 22.762 | 31.11 | 30.03 |
| 700 ms | 3.525 | 20.169 | 22.625 | 32.98 | 32.55 |
| 2,000 ms | 3.530 | 20.159 | 22.495 | 33.16 | 32.43 |

Trimming 700 ms avoids a slow startup burst in this 4.211 s trace.
Over the remaining 3.511 s, 251 warps give 71.49/s. Mean cost was
0.080 + 15.522 ms across 67 draw pairs, 3.274 ms across 80 extra
Dawn batches and 3.748 ms across 79 XR batches. The all-per-XR check
includes 26 additional GPU-main events. Replacing each stage duration
with its own lower or upper quartile yields 34.21 or 32.51 fps. These
mixes are neither frame percentiles nor confidence intervals. The mean
mix needs 2.456 ms less GPU work even after eliminating idle gaps.

### Likely transport cost

The measured RGBA8 format matches the mailbox format. In Chromium
`b8b3d567f935b5119cf60ac377e3b9cfcc8bc657`, Blink's
`XRGPUBinding::createProjectionLayer` wraps a side-by-side mailbox.
`XRGPUTextureArraySwapChain::OnFrameEnd` encodes a direct copy for
each layer and discards the source in a separate submit. Android's
`OpenXrGraphicsBindingOpenGLES::RenderLayer` then draws the shared
texture into a runtime swapchain with opacity, orientation and
overlay handling. These are candidates for the extra Dawn and XR
jobs respectively. Wire sizes alone cannot confirm the association.

One 2560×1440 RGBA8 read and write moves 28.125 MiB of logical pixels,
about 1.02 GiB/s at 37 fps per stage. This is not measured bus traffic.
Time the two paths with GPU markers or matching controlled captures.
For a fast path, test direct import of a runtime-owned shared buffer
only when formats, color space, orientation, protection and opacity
match and overlays are absent. Preserve acquisition and release fences,
discard semantics and the two separate eyes. Keep the existing path
for all other cases.

## Is the app waiting to request its next frame?

```sh
python3 -m unittest test_dawn_overlap
python3 dawn_overlap.py chrome.jsonl kernel.kgsl --trim-ms 700
```

Match intervals between consecutive `ExecuteRAFCallbacks` starts on one
renderer. Require exactly one request, end, wait, frame-data send and
OpenXR queue event. The common unsplit workload contains three Dawn
wire calls queuing two, zero and one batches in order. Reject ambiguous
or clipped cycles. Join retirement against the next cycle only across
adjacent accepted intervals. A negative delta means the first event
preceded the second. Quantiles use the same lower ranks as flow.py.

In this capture all 79 complete cycles met these criteria. All 79
requests preceded return from `xrEndFrame` by a median 16.966 ms.
The XR thread queued its batch inside that call every time. The next
`xrWaitFrame` always started afterwards, a median 0.850 ms later.
75 of 79 requests showed a matched `DelayedGetFrameData` interval,
median 16.634 ms. In the pinned Chromium `openxr_render_loop.cc`,
`ShouldDelayGetFrameData` can defer the next pose while one is
outstanding. `ClearPendingFrame` serves a deferred request after ending
the frame. The trace does not encode the exact reason for each deferral.

| Next event relative to previous XR batch retirement | Earlier | Median ms |
| --- | ---: | ---: |
| Callback entry | 53/78 | −7.028 |
| Callback return | 37/78 | +0.244 |
| First Dawn wire call | 34/78 | +2.057 |
| Second batch queued from that call | 9/78 | +12.034 |

The callback overlaps prior XR work more often than the main draw does.
An extra frame slot cannot make these already-issued requests arrive
earlier at the app. Test overlapping command translation with prior work
and reducing image transfers while preserving each acquire/release fence.
Retirement here is a driver event, not display time or completion of
all contexts. Do not add these signed offsets to the GPU budget.

## Separate driver queueing from ring residence

Set `PACIFIC_TRACE_ANCHOR=1` in the sample runner and trigger paired
capture on the first `gpu-window` line. Starting on button press risks
tracing only startup. Choose the compositor context as above.

```sh
python3 -m unittest test_dawn_queue
python3 dawn_queue.py chrome.jsonl kernel.kgsl --warp-context 22
```

Group complete Dawn wire calls by byte count and the ordinal of each
batch within the call. Compare wire entry to KGSL queue, driver queue
to submitted event, paired ring snapshot to GPU start, and GPU elapsed
time before and after subtracting nested warp. The snapshot precedes
the hardware write-pointer update. Its distance to GPU start includes
earlier pending work. Wire entry to a second batch includes the first
batch's admission. These times overlap and should not be summed.

The 4.4 driver pairs `local_clock()` and RBBM ticks at the ring. Its
`time` field prints seconds plus a microsecond integer with no padding,
so `235.8715` means 235.008715 seconds. Compare successive snapshots
across contexts. The accumulated wall-minus-GPU residual tests whether
a continuous 19.2 MHz counter explains elapsed wall time. The ftrace
clock can differ from `local_clock()`. Do not use their difference as
a scheduling delay. Skipped pairs or wraps invalidate a claim about
the full trace. These are separate runs from the JS timestamp control.

* `ring_warp`, `ring_other` and `ring_uncovered` partition each
  snapshot-to-start interval. Take the union of GPU start/stop spans
  across contexts, counting overlapping warp time once. Uncovered
  ticks can include preemption or queue overhead.
* `wire` begins at the enclosing Dawn call. `stage` begins at the
  preceding KGSL queue event in that call, or at entry for the first
  batch. `stage_without_submission` excludes the union of all
  submitted-to-retired spans on the wall clock.
* `cpu_min` and `cpu_max` bound thread CPU time using Chrome's
  per-thread timestamps at entry, return and nested events. A thread
  can advance by at most one microsecond per microsecond of wall time.
  Allow 25 µs of clock pairing error at each observation by default
  (`--anchor-us`). At each interval boundary, use all observations
  in the call to bound the thread clock. The lower CPU bound is the
  earliest feasible end minus latest feasible start, clipped to zero.
  The upper bound uses the opposite endpoints, clipped to wall time.
  Missing CPU samples give no attribution. Reject inconsistent clocks.

## Which part of a frame has no submitted GPU work?

```sh
python3 -m unittest test_queue_cycles
python3 queue_cycles.py chrome.jsonl kernel.kgsl
```

Require one complete `ExecuteRAFCallbacks` between frame data send
and the start of the matching sync token. Count only complete
wait-to-wait cycles inside the token window. For each disjoint
interval, subtract the union of all KGSL submitted-to-retired spans.
The separately reported Dawn entry to second queue interval overlaps
this partition. Do not add the two. Gaps in submitted coverage are
opportunities for better overlap, subject to tracing overhead.

In run 285, 95 cycles averaged 42.432 ms with 6.275 ms uncovered.
The mean uncovered portions were 1.019 ms after frame data send
before callback entry, 0.772 ms executing the callback, 1.079 ms
before the sync token, 3.022 ms in the token and 0.383 ms elsewhere.
The 3.403 ms overlapping Dawn interval accounts for part of the same
time. The largest single gap was 82.710 ms in a 165.884 ms cycle,
including a 68.384 ms V8 minor collection. GPU clock ticks alone
cannot reconstruct unscheduled CPU time, GC or counter pauses.
