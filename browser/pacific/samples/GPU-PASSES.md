# Native-size WebGPU input selection

Use the [disposable RAM guest](AUTOMATION.md) and the pinned archive.
The standard page has a fixed benchmark camera in both views. These
controls still submit two distinct XR render passes and preserve the
original mesh, shader programs and scene. Test real eye disparity in
an interactive scene separately.

```sh
export PACIFIC_PACKED=lod-benchmark PACIFIC_SCALE=1 PACIFIC_ENCODER=bundle
export PACIFIC_MESH=original PACIFIC_QUEUE=two PACIFIC_XR_SETTLE=1
PACIFIC_GPU_PASS=profile-resolve node cdp.mjs webgpu/input-selection-benchmark.html
```

Leave PACIFIC_GPU_PASS unset for the [ordinary timing control](QUEUE.md).
The driver reports the exact source hashes. A changed sample fails closed.

- `profile` requests timestamp-query if the XR adapter supports it.
  Sample one submission in eight within the scored window. Time the
  shared ripple compute pass and each eye including its inline resolve.
  The asynchronous readback skips a sample while the buffer is busy.
  No extra queue submit or synchronous wait is needed.
- `profile-resolve` also repeats the right-eye viewport and bundle with
  the same cleared multisampled surfaces, discarding color and depth
  and leaving the real XR output alone. Subtract that pass from the
  preceding right-eye draw plus resolve. The paired delta is an
  estimate. Cache order, dead store elimination, timestamp precision
  and higher priority warp submissions can bias it. Keep negatives.
  Never present this instrumented frame rate as ordinary throughput.
- `no-ripple` and `no-msaa` click the respective page controls one at a
  time. They deliberately change quality. An individual delta includes
  the resulting changes in other GPU work and scheduling.

## Go observation

Run 270 captured 32 of 32 attempted GPU samples with no invalid,
overlapping or skipped intervals. The two-slot trial produced 378 stereo
callbacks and 756 real resolves. Both stores discarded. The sample
requested transient 4× color and depth. During the measured work, GPU
clock samples reported 652.8 MHz.

| GPU interval, ms | Mean | Median | p95 |
| --- | ---: | ---: | ---: |
| Shared ripple compute, 793 workgroups | 0.548 | 0.432 | 0.492 |
| Left draw and resolve | 11.853 | 12.376 | 18.406 |
| Right draw and resolve | 12.268 | 12.460 | 14.776 |
| Right replay without resolve | 11.658 | 11.902 | 14.131 |
| Paired resolve estimate | 0.610 | 0.619 | 4.167 |
| Combined gaps between real passes | 0.004 | 0.004 | 0.005 |
| Compute start through right completion | 24.673 | 25.304 | 33.567 |

The per-draw timestamps may include preemption by timewarp. These
GPU measurements do not count idle time before the first pass or
after the last. The expensive interval is drawing the eyes. Even
eliminating the measured ripple pass would save under 1 ms on average.
Run 269 timed out at DevTools and supplies no valid pass measurements.

Test the observer with `node --test gpu-pass.test.mjs`. Optional
SAMPLE_RESPONSES fixtures exercise the real hash-checked inputs.

## Index ordering control

`tile` visits 7 × 16 patches of the existing grids. The existing
renderer walked rows of 321 or 513 vertices. Narrow bands bring the
next use of each vertex closer. Position, UV and normal data, winding,
triangle membership and the number of indices are unchanged. Changing
order can still affect exact depth ties. The host test compares every
triangle of the supported grids. `profile-tile` adds the GPU timestamps.

## MSAA allocation control

`reuse` keeps both per-eye resolves but directs two ordered clear and
discard passes to the same multisampled color and depth buffers at equal
extents. Mismatched extents retain separate allocations. At 1280 × 1440
the removed pair would occupy 56.25 MiB for 4-byte color and 4-byte depth
at 4× in ordinary memory. Transient backing, compression or other layout
decisions may make the physical difference much smaller. Compare system
and GPU memory before claiming savings. `profile-reuse` adds timestamps.

## Buffer binding and upload controls

`compact` combines three attributes backed by one interleaved vertex
buffer into a single slot, without changing strides, formats, offsets
or shader locations. It checks all frame constants once per destination
and skips only identical uploads. Changing either eye or the lights
updates its buffer as before. `combined` adds MSAA reuse. `clustered`
adds both MSAA reuse and tiled index ordering. Prefix any of these with
`profile-` for timestamps. Keep scores from uninstrumented runs separate.
Run `node --test gpu-workload.test.mjs` with SAMPLE_RESPONSES to check each
layout variant against pinned sample files, including simulated per-eye
attachment and upload checks.

## One minute at native resolution

Add `PACIFIC_SUSTAIN=60` to the uninstrumented run. Start early in
the RAM lab with normal thermal and battery limits. The driver refuses
to start past 195 seconds of guest uptime. Keep the normal guest watchdog
and leave time to exit. Do not combine this option with timestamp
profiling or quality reductions.

The pinned page change extends its first measurement period from 10
seconds to 60. Warmup remains five seconds. Use the ordinary first-load
score and the separate `minute` report. Both observers must count exactly
the same first 10 seconds. Six non-overlapping intervals end on the first
frame at or after each successive 10-second boundary. The report includes
callback intervals from XR timestamps and from performance.now(), plus
the p95 and worst arrival gap. It can distinguish a long stall from a
steady rate. A truncated or unordered measurement fails the minute check.
`minute.all37` requires all six windows to reach 37 fps on both clocks.

These are application measurements. Match compositor and display samples
separately before claiming presentation cadence. Check the entire interval,
including the slowest section, when comparing thermal behavior.

## Split the two GPU submissions

Try `PACIFIC_GPU_PASS=split` to let the GPU start the first eye while
Dawn translates the second. Both commands share one XR frame, one pose,
one animation update and the same queue. Both array layers resolve before
handoff in queue order. JavaScript submits before returning from the same
synchronous callback. The existing frame-completion promise covers both
submissions. This can increase submission overhead.

Use `split-combined` or `split-clustered` for the corresponding full
quality variants. All three support the one-minute run. Keep timestamp
instrumentation on the original unsplit submit. Check two submissions
and two rendered passes per completed stereo frame and one promise
per pair. The host test verifies command and pose order. Examine actual
compositor handoff and both eyes separately to exclude display skew.

In `profile-resolve`, `rightEndToReplayBegin` measures the GPU timestamp
gap after the real right render ends and before the diagnostic replay
begins. This can reveal work emitted between passes. A small value says
nothing about a copy inside the render timestamps or asynchronous work
finishing later. This is not a standalone copy timer.

## Compare resolve destinations

Use `PACIFIC_GPU_PASS=profile-layers` to test whether a nonzero array
layer makes an otherwise identical resolve more expensive. This is a
timing diagnostic, excluded from sustained runs. One 1280×1440 two-layer
RGBA8 or BGRA8 texture adds about 14 MiB before driver temporaries.

Each sampled frame first renders the normal stereo pair. Replay the
same right-eye render bundle twice on the original cleared and discarded
MSAA surfaces. Each replay resolves to one scratch layer, and order
reverses on successive valid samples. The live XR output is untouched.
A one-pixel copy from each destination and an empty, timestamped compute
pass follow each replay. Use the timestamp delta through the marker to
look for work outside the render-pass timestamps.

* `pairedLayerDelta` is layer 1 minus layer 0 within the render stamps.
* `pairedLayerWithMarkerDelta` also covers the pixel copy and marker.
* Compare `layer0FirstDelta` with `layer1FirstDelta` before drawing
  conclusions. The sign remains layer 1 minus layer 0 for both orders.

A delay is evidence of extra cost on this path. The pass and marker
times may include other work, preemption and layout transitions. They
cannot prove an internal copy occurred or replace a driver capture.

## Reduce grid index bandwidth

Use `PACIFIC_GPU_PASS=strip` for one restart-delimited triangle strip
per grid row within the existing draw call. The active 320×160 and
512×96 surfaces need 201,472 uint16 indices per eye instead of 602,112.
Both still process all 200,704 grid triangles in their original order.
The same vertices, animation, WGSL, depth, 4× MSAA, view selection and
per-eye resolves apply. Other objects use triangle lists as before.

`strip-combined` adds compact bindings and reuses discardable surfaces.
`split-strip` additionally splits the stereo submission. Each supports
a full minute. Prefix either unsplit control with `profile-` for GPU
timings. Use `node --test gpu-workload.test.mjs` to expand the strips
back to triangle triples, check winding and detect a restart collision.
Check actual output on the target driver before enabling by default.

## Diagnosing a session that stops making progress

The minute control reports XR callback requests, entries, normal returns,
submission promises, completions, document and XR visibility, and the
first 16 document lifecycle events. Its normal 300 ms host poll emits
one `xr-gap` record per stalled callback after 1.5 s of page clock time.
Absence of this record does not rule out a blocked renderer. The host
must still be able to run a page evaluation. Neither observer schedules
an extra frame, resets the pose, injects input or makes a failed window
count toward the minute.

In RAM trial 273, 1,572 callbacks completed and the queue reported
1,572 resolutions at teardown. Five complete intervals averaged
27.13 fps, then no frame arrived for 32 seconds. Monado had already
started frame 1,586, continued to track and warp, and waited for the
browser. Ending the session allowed the browser to release the image.
The 60-second idle timer for hidden, silent Android documents deserves
a separate check. An immersive Android activity can cover its own page.
A hidden document alone is insufficient to diagnose a freeze.

For an isolated comparison only, add `--disable-features=stop-in-background`
to the temporary guest Chrome command line before browser startup.
Restore it when the test ends. Do not ship this flag across unrelated
tabs. Require a complete minute plus runtime and display evidence, and
compare the lifecycle records to an untreated session before assigning
causality.

## Account for the whole frame interval

Use the original-mesh bundle control above, with the two-slot cap. The
`profile-queue` pass instruments the same renderer as `combined`. It stores
six timestamps per scored submission, resolves every 16 frames plus the
tail in the real command buffer and reads back asynchronously. It does
not enqueue another frame, add a GPU submit or explicitly wait inside
the callback. The extra writes and readback still affect throughput.
Run the uninstrumented control in a separate session. For the inline
resolve differential use `profile-combined-resolve`, which repeats the
right eye without resolve using the same combined layout. That replay
is additional GPU work, so compare the two paired pass durations only.

```sh
PACIFIC_GPU_PASS=profile-queue node cdp.mjs webgpu/input-selection-benchmark.html > queue.log
python3 profile_queue.py queue.log
node --test gpu-queue.test.mjs
python3 -m unittest test_profile_queue
```

Each trace row gives the callback ordinal, six JS times (request,
callback entry, queue submit, submit return, promise creation and
completion notification), then six GPU times (begin/end for ripple,
left and right). All use ms. The first GPU timestamp sets its own zero.
Resolve is inline in each eye. Require every scored frame including
the tail, with no dropped ordinals, reversed timestamps or overlap.

Compare two decompositions of adjacent submissions independently.

* JS submission interval includes submit through promise creation,
  the gap until the next XR callback request, request to callback entry
  and callback to submit. Starting with the second submission, measure
  how much of the request gap is spent waiting for the previous
  completion promise to release a slot.
* GPU start interval includes ripple, left and right eye draws with
  resolve, the gaps between passes and the gap to the next ripple.
  The intervals can include preemption and miss clock-gated idle time.

The script checks whether submission precedes first GPU execution and
the last GPU write precedes JS notification. By default allow 0.2 ms of
JS timing error per endpoint and 200 ppm relative drift. A null result
means there is no consistent clock mapping under those assumptions.
The pausable model also allows a nonnegative stall of the GPU clock.
The reported bounds are conditional estimates. They cannot establish
exact queue residence, individual driver costs or photon latency.

On Go run 283, 273 consecutive submissions yielded 272 intervals.
JS submit to submit averaged 36.586 ms, split into 1.035, 14.610,
18.588 and 2.353 ms respectively. The previous promise delayed 246 of
271 eligible requests, averaging 14.511 ms over all 271. GPU start to
start averaged 33.614 ms, split into 0.642, 10.576, 10.568, 0.004
and 11.824 ms. A continuous clock failed the consistency check.
Use [paired kernel traces](../fences/DAWN-SUBMIT.md) to resolve the
difference instead of charging the entire gap to the app.

## Single-sample eye timing

For a grid control, `PACIFIC_AA=1 PACIFIC_GPU_PASS=profile-queue`
records each eye's direct color store. It requires clear/load, store
and discardable depth on both render passes, zero resolve targets
and a live unchecked MSAA box. Four-sample trials still require
two resolves per frame. Direct draws are called `leftDraw` and
`rightDraw`. They cannot yield an inline resolve differential.
Both paths accept `PACIFIC_OBSERVER=compact`. This diagnostic adds
GPU timestamp traffic and must be scored separately from plain draws.

For a separate control, set `PACIFIC_QUEUE_TIMING=1` with
`PACIFIC_GPU_PASS=combined` on a 10-second run. This reuses the
observer's existing calls to track JS submission, promise creation,
slot release, next request, callback entry and completion notification
without GPU queries or readback. A preallocated array holds timestamps.
After the run, use `python3 profile_queue.py queue.log` on the single
CDP invocation. Check `complete_intervals_ms` for means over exactly
the same intervals. The first five phases sum to submit spacing.
The gate is zero whenever the oldest relevant promise has already
resolved. Request-to-callback includes the browser and XR runtime.
No GPU execution or scanout time is inferred by this control.
