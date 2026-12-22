# How much GPU work fits at 37 stereo frames and 72 warps per second?

At **1280 × 1440 per eye** the full WebGPU input-selection geometry
sustained **42.27 app frames/s** with 1× sampling and all six material
iterations. All six ten-second windows cleared 37 fps. Native timestamps
showed **42.15 fresh pairs/s** and **70.97 presentations/s** with
72 Hz asynchronous timewarp. There were 57 missed scans. At 4× MSAA,
a smaller mesh sustained **40.68 app frames/s**. The original mesh
at 4× missed the target in every window.

A scheduling hint made the largest difference in the final tests.
On the same reduced 1× workload the unhinted run delivered 35.85 fps,
and the hinted run delivered 43.05. In a separate native Vulkan test,
avoiding producer collisions reduced missed scans from 42 to 20.
The native producer change does not run in Chrome.

These are modified, fixed-camera measurements. The sample's higher
68.4 fps threshold was not reached. The patches are opt-in lab tools.
No browser binary or permanent headset software was installed.

## Three clocks, three experiments

The starting point is the [60-second run on boot 282](pacific-warp-deadlines.md).
ChromePublic 162, 1280 × 1440 per eye, two render passes, a 4× transient
MSAA pair, animated geometry, indexed bundles and two outstanding JS
queue promises. The page uses the same benchmark camera for each eye.
Both layers must be rendered. This workload cannot demonstrate stereo
parallax. The browser used Monado IPC in an Android 14 RAM guest on
Pacific. All page edits are diagnostic workloads. They do not change
the unmodified official sample or implement native WebGPU multiview.

* **Browser wall time.** 1,622 callbacks over 60.031 seconds is 27.02 fps.
  The mean interval is 37.01 ms. Reaching 37 requires 27.027 ms or less,
  a saving of 9.98 ms per interval. Timewarp reusing the last image
  does not count as a new frame.
* **Pass timestamps.** Boot 283 collected 273 consecutive labeled GPU
  profiles in a ten-second scored interval. Use the 272 complete
  adjacent pairs to include the gap from the right eye to the next
  ripple. Measured throughput was 27.27 fps.
* **Queue and ring timestamps.** On boot 285 we triggered Chrome and
  KGSL tracing *inside* the scored interval. The four-second overlap
  contained 97 completed synchronization tokens and 293 warps. Tracing
  was expensive. The ten-second score fell to 22.88 fps. Use this run
  for identifying work, never as an uninstrumented baseline. A previous
  trigger on boot 283 recorded session startup without a complete token
  and was discarded.

## Where the time goes

Times in milliseconds, per adjacent pair on 283. The original meshes
have 320 × 160 and 512 × 96 quads. Both update every frame.

| Browser GPU timestamps | Mean | Median | p95 |
| --- | ---: | ---: | ---: |
| Ripple, 793 workgroups | 0.642 | 0.423 | 4.267 |
| Left render and resolve | 10.576 | 11.086 | 13.721 |
| Right render and resolve | 10.568 | 11.009 | 13.768 |
| Gaps between these passes | 0.004 | 0.004 | 0.006 |
| Right end to next ripple | 11.824 | 11.308 | 19.892 |
| Start to start | 33.614 | 33.534 | 39.712 |
| JS submit to submit on host clock | 36.586 | 34.400 | 53.800 |

The GPU timestamp intervals include intervening high-priority work.
The GPU clock accumulated 2.972 ms less than JS per interval. A fit
assuming an always-advancing GPU clock fails. The GPU gaps cannot be
read as host idle time. The two-slot gate deferred 246 of 271 requests
for a mean of 14.511 ms across the 271 intervals. Once space was
available the next request followed in 0.062 ms on average. Submission
through promise delivery averaged 51.51 ms, overlapping several jobs.
These dependencies overlap. Adding them would double count work.

### Hardware queues

Means in milliseconds from KGSL on boot 285. Match handles, submit and
retire events with the Chrome trace. The 2,104-byte two-job call is the
most common rendering submission. The 848-byte call has a single job.
Job sizes and chronology alone cannot prove which specific image copies
are encoded. The two [browser transport passes](pacific-direct-images.md)
are candidates for that single job and the XR job.

| Job | n | Queue to submit | Ring wait | Earlier work in wait | Warp in wait | GPU elapsed | Nested warp | Exclusive GPU |
| --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| First of pair | 79 | 0.200 | 9.090 | 6.817 | 2.217 | 0.080 | 0 | 0.080 |
| Main draw | 79 | 0.148 | 6.363 | 4.587 | 1.730 | 24.763 | 6.556 | 18.207 |
| Other Dawn | 96 | 0.914 | 23.082 | 16.968 | 6.099 | 3.692 | 0.918 | 2.774 |
| XR | 96 | 1.151 | 20.216 | 14.767 | 5.431 | 3.610 | 0 | 3.610 |
| Compositor | 293 | 0.082 | 0.626 | 0.607 | 0 | 3.718 | 0 | 3.718 |

All 96 matched XR dependencies had expired before enqueue. Median
OpenXrRenderLoop WaitOnFence took 0.161 ms, p95 0.349 ms. Only 0.046 ms
of the main ring wait was uncovered by other GPU work on average.
Removing explicit fences would endanger image ownership without
recovering the waits shown here.

Across 95 complete cycles, 6.275 ms on average had no observed submitted
GPU work, with a median of 0.729 ms and p95 of 26.137 ms. This includes
1.019 ms between sending the pose and entering the callback, 0.772 ms
in the callback, 1.079 ms up to the token, 3.022 ms during the token and
0.383 ms elsewhere. Dawn processing through the main enqueue overlapped
3.403 ms of these holes. Its full span averaged 8.255 ms, including an
estimated 5.632–6.667 ms of thread CPU time.

### What reduction is necessary?

At 3.718 ms per warp, 72 warps consume about 268 ms of each second.
With perfect overlap, that leaves **19.79 ms of GPU time per app frame**
at 37 fps. The representative job mix costs **24.67 ms**. At unchanged
warp, XR and other Dawn cost, the large draw must fall from 18.207 ms
to **13.33 ms or below**, a cut of at least **26.81%**. Counting every
GPU-main and XR job gives a more conservative 25.074 ms of app work.
The modeled throughput with zero submission holes is 29.68 fps for
the representative mix and 29.21 fps counting all work. Removing the
first 700 ms still leaves a 5.432 ms representative deficit.

Each millisecond of uncovered time per frame consumes another millisecond
of the app budget. Keeping the traced mean hole would require a draw
near 7.05 ms. This is a sensitivity estimate. Tracing, garbage collection,
queue depth, clocks and geometry affect those gaps. A 26.81% reduction
in draw *time* cannot be converted directly to a triangle or instruction
count. Use measured quality steps and the full-minute acceptance test.

## Quality and cadence experiments

All tests in the following table retained the same native dimensions, two independent render
passes, moving geometry, textures, ripple, head pose requests, timewarp
and six iterations in the procedural material. The grid controls change
the two animated meshes only. The room is another 16,092 indices per eye.
A 70% grid scaled both axes of each mesh. The balanced variants spend
more of the knot's vertices along the bend, cull only the sphere's back
faces and specialize the room's dielectric lighting. No view or rendered
background was cached. See [mesh definitions and captures](../browser/pacific/samples/QUALITY.md).

| Trial | Mesh triangles/eye | Groups | Samples | Limit | App fps | Fresh/s | Displays/s | Missed | Peak °C |
| --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| 283 GPU timestamps | 200,704 | 793 | 4 | 2 | 27.27 | 27.36 | 70.08 | 18 | 74.6 |
| 283 proportional 70 | 98,148 | 390 | 4 | 2 | 29.69 | 29.71 | 70.42 | 15 | 75.9 |
| 287 balanced 41 | 33,512 | 136 | 4 | 2 | 28.97 | 28.86 | 69.94 | 18 | 66.6 |
| 287 balanced 45 | 40,864 | 165 | 1 | 2 | 32.17 | 32.01 | 69.62 | 23 | 68.8 |
| 287 balanced 41 | 33,512 | 136 | 4 | 3 | 29.93 | 29.89 | 70.12 | 18 | 71.4 |
| 288 single-sample timestamps | 40,864 | 165 | 1 | 2 | 29.43 | 29.45 | 70.32 | 16 | 66.9 |
| 288 balanced 45 | 40,864 | 165 | 1 | 2 | 30.82 | 30.61 | 70.82 | 11 | 69.1 |
| 288 41 + resolve replay | 33,512 | 136 | 4 | 2 | 28.77 | 28.71 | 70.42 | 15 | 71.4 |

These are short measurements. Count app callbacks over the benchmark's
first ten scored seconds. Count presentation fences and temperatures
in the final ten seconds ending at first use of the last source.
Startup, readback and stage order matter. Runs 287 and 288 include the
[atlas filter](../platform/pacific/monado/service/SUBIMAGE.md).
Run 288 also includes the [experimental share budget](../platform/pacific/linux44/WARP-DEADLINES.md).
The third slot was never needed. The measured peak remained two.
Reducing mesh count by 83.30% at 4× or 79.64% at 1× did not reach
37 fps. The single-sample result changes both mesh and sample count.

### What became limiting?

* **Fill and resolve.** Run 288 collected all 36 paired 4× probes.
  Mean compute, left plus resolve, right plus resolve, and intervening
  gaps were 0.212, 5.069, 4.161 and 0.004 ms. The discarded right-eye
  replay averaged 5.012 ms. Subtraction gave a +0.304 ms median but a
  −0.851 ms mean. Preemptions can fall on either member. This does not
  establish a negative resolve cost or an exact per-eye saving.
* **Draw time.** At 1× with the balanced 45 mesh, 295 labeled frames
  on 288 gave 294 adjacent intervals. Mean ripple was 0.236 ms,
  left 3.021, right 2.994 and inter-pass gaps 0.004. The remaining GPU
  timestamp interval was 16.216 ms. The counter advanced 22.471 ms
  per 33.967 ms of host submit time. The direct store path had no
  separate multisample resolve.
* **Browser wait.** The JS gate blocked 12 of 293 eligible requests.
  On average JS spent 0.702 ms submitting through promise setup, 0.183
  on the slot, 0.049 requesting the next callback, 30.711 from request
  to callback and 2.284 from callback to submit. The request interval
  contains pending GPU work, Chrome's frame lifecycle and scheduling.
  Even with instant drawing inside the callback, that measured wait by
  itself exceeds 27.027 ms. Holding all other costs fixed requires
  cutting about 6.90 ms from that interval. This interval includes work on other threads.
* **OpenXR.** In the separate 30.82 fps run, 305 adjacent runtime
  cycles averaged 32.421 ms. WaitFrame entry to the last LocateSpace
  return took 4.134 ms, that return to ReleaseSwapchainImage entry
  23.032 ms, release through EndFrame 3.371 ms and the return to next
  WaitFrame 1.884 ms. Thread CPU averaged 4.982 ms. The calls and
  the JS stages overlap. The start and end of the two intervals differ.
* **Clock response.** At 1× the share policy sampled 652.8 MHz at
  all 19 points compared to zero of 18 on 287. Display misses dropped
  from 23 to 11 but callback fps fell. Preserve the older governor as
  default. The measured gaps do not justify lowering shading quality
  again on the assumption that a GPU-only bottleneck remains.

The largest gap in submitted GPU work in the 285 trace was 82.710 ms.
The surrounding 165.884 ms cycle included 68.384 ms of renderer V8 minor
collection, 7.920 ms of which was thread CPU. Worker wall times were
much larger than their CPU times. The collection and GPU hole overlap.
The trace lacks the scheduler events needed to distinguish a worker
waiting to run from a worker waiting on another thread. Compaction
counters also advanced during the wider VM sampling interval. That
does not prove a specific compaction stall caused the delayed callback.

## Sustained browser test

Run 290 combines the 45 mesh, single sampling, sphere culling, lean
lighting, unchanged six-iteration material, draw reuse and app-owned
discarded depth. Both eye passes use a full-size 1280 × 1440 attachment.
The [binding still receives color for both eyes](../browser/pacific/samples/QUALITY.md).
The depth buffer is cleared between eyes. The use of local depth is
restricted to this projection test without submitted depth.

Use the [benchmark setup](../browser/pacific/samples/AUTOMATION.md)
and pinned WebGPU corrections with the following environment from
`browser/pacific/samples`.

```sh
PACIFIC_PACKED=lod-benchmark PACIFIC_SCALE=1 PACIFIC_ENCODER=bundle \
PACIFIC_MESH=original PACIFIC_QUEUE=two PACIFIC_XR_SETTLE=1 \
PACIFIC_GPU_PASS=combined PACIFIC_XR_PRIME=2 PACIFIC_GRID=45 \
PACIFIC_GEOMETRY=balanced PACIFIC_ROOM=lean PACIFIC_AA=1 \
PACIFIC_DEPTH=local PACIFIC_CPU=draws PACIFIC_OBSERVER=compact \
PACIFIC_SUSTAIN=60 node cdp.mjs webgpu/input-selection-benchmark.html
```

Use the same service atlas and governor share experiments as 288.
Disable client API timing. Keep service timing, deadline feedback
and [event batching](../platform/pacific/monado/service/EVENTS.md)
with IPC mode 59. Logs confirmed nice −10. Add
`SyncPointGraphValidation` to the guest browser's enabled features.
[Chrome's VerifyFlush](https://github.com/chromium/chromium/blob/b8b3d567f935b5119cf60ac377e3b9cfcc8bc657/gpu/ipc/client/gpu_channel_host.cc#L286-L297)
has a conditional fast path. Passing the flag does not establish how
often the path ran. Use a dynamically linked read-only telemetry
helper. Static libc initialization failed on this kernel. Score with
[webgpu_minute.py](../platform/pacific/monado/service/WEBGPU-MINUTE.md)
and `--samples 1`. Run `missed.py` with the report's exact start and
end times. Do not compare startup, readback or idle time after exit.

Display columns below use adjacent SurfaceFlinger polls. Native
presentation cross-checks that include the final unpolled intervals
are described separately. Peaks are hottest-die samples within the
matched display window.

| Run | Frames | Wall fps | Six wall-clock intervals (fps) | Fresh/s | Presented/s | Missed | Peak °C |
| --- | ---: | ---: | --- | ---: | ---: | ---: | ---: |
| 282 | 1,622 | 27.02 | 24.17, 29.16, 27.12, 27.37, 28.80, 25.50 | 27.02 | 69.82 | 126 | 83.6 |
| 290 | 2,152 | 35.85 | 34.72, 35.23, 37.47, 36.10, 35.90, 35.69 | 35.74 | 70.76 | 70 | 67.2 |
| 293 | 2,584 | 43.05 | 42.49, 42.85, 42.98, 42.75, 43.71, 43.53 | 42.80 | 71.31 | 37 | 69.8 |
| 294 | 2,441 | 40.68 | 40.00, 39.07, 40.44, 41.86, 41.26, 41.47 | 40.55 | 70.64 | 76 | 73.6 |
| 295 | 2,071 | 34.50 | 33.85, 34.69, 33.92, 35.80, 34.34, 34.43 | 34.52 | 70.96 | 57 | 72.8 |
| 296 | 2,538 | 42.27 | 41.05, 42.45, 42.67, 41.76, 42.53, 43.19 | 42.17 | 70.97 | 57 | 71.9 |

In 290 the minute took 60.0234 seconds on the wall clock. At that
duration the 37 fps target needs 2,221 frames. The equivalent average
interval reduction is **0.865 ms**. The slowest interval needs about
1.78 ms. Even eliminating the entire 153.5 ms outlier is insufficient.
The p95 gap was 40.8 ms versus 50.3 in 282. All 135 GPU frequency
samples were at 652.8 MHz. The observer recorded no limited samples.
This is a combined experiment. None of the gain can be assigned to
a single flag, mesh or runtime change.

The 59.967-second matched display span included 4,313 warps with
4,288 marked tracked. Median warp GPU time was 3.281 ms. Median
pose to present was 21.478 ms. A nominal 72 Hz display can repeat
a buffer across multiple scans. The 70 lost scans occurred in
69 intervals. The largest excess was wake to pose in four, pose to
submit in nine and after submission in ten. Of 46 ready images, 44
were acquired before the previous presentation. Of those, 16 were
dropped. The 28 eventually shown had a median 8.285 ms target-to-latch
delay versus 1.491 ms ordinarily. This warrants tracing SurfaceFlinger
even when the app frame rate is adequate. The browser run did not
collect the scheduling trace used in the separate native test.

### Idle-core wake experiment

For 293, add [the per-thread wake experiment](../platform/pacific/linux44/wake-idle/README.md)
to 290. Select the OpenXR loop, Chrome GPU main and I/O threads and
renderer main and I/O threads. Let the Qualcomm HMP scheduler consider
idle processors at a wakeup. Keep the clocks, affinity and priorities
under the same policies. Verify all five old values are zero and the
readback is one throughout the scored minute. At teardown the OpenXR
thread exited. The worker verified restoration to zero for the four
surviving threads. Child threads may inherit the setting, so this
belongs in an isolated RAM trial.

* All six windows passed on both XR and arrival clocks. The slowest
  arrival window reached 42.49 fps. The p95 gap fell to 33.2 ms,
  with a maximum of 132.2 ms. The original 37.01 ms mean interval
  is now 23.23 ms. This does not guarantee a frame every 27 ms.
* The compositor delivered 71.31 presentations/s in a matched
  59.995 seconds. Of 4,314 warps, 4,286 were marked tracked.
  There were 35 unpresented warps and two skipped slots. The 37
  delays split into three wake, eight before submission, ten after
  submission and 16 ready. Median pose to present was 21.465 ms.
  No through-lens timing or controller interaction is measured here.
* All 135 clock samples were again at 652.8 MHz. The median warp
  **increased** from 3.281 to 3.382 ms. Median and peak die samples
  were 67.4 and 69.8 °C. One pair of runs does not establish thermal
  equilibrium or isolate run order and instrumentation overhead.

From [timing.py](../platform/pacific/monado/service/timing.py) take the
P rows whose prediction timestamp lies strictly inside each matched
display minute. Compare only adjacent client IDs. Durations below are
arithmetic means in milliseconds. The last column overlaps the next
interval. One discontinuity in 290 is excluded.

| Run | P pairs | Prediction to begin | Begin to delivery | Delivery to next prediction | Total | Delivery to GPU completion |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| 290 | 2,147 | 0.637 | 25.204 | 2.046 | 27.887 | 4.052 |
| 293 | 2,580 | 0.566 | 21.172 | 1.494 | 23.233 | 5.897 |

The gain was concentrated between beginning the frame and delivering
it to Monado. The GPU was still working for **longer** after delivery.
This is consistent with better overlap. It does not prove every saved
millisecond was a runnable stall. Scheduling samples spanning the
active hint in 293 still show 212 ms/s runnable on the GPU main thread,
128 on the renderer and 113 on the XR loop. The 290 worker did not
record the corresponding per-thread counters. Repeat with the read-only
control marker before attributing a precise scheduling delta.

### Raise sample count at the same resolution

Run 294 kept the wake hints and changed the sample count to four on
grid 45. All six XR and wall-clock intervals passed. The slowest
window reached 39.07 fps on both clocks. The p95 app gap grew to
36.7 ms with a maximum of 276.5 ms. Begin to delivery averaged
23.094 ms across 2,438 adjacent pairs. Delivery to GPU completion
averaged 10.922 ms overlapping subsequent work. All 134 samples were
at 652.8 MHz. No clock-limited samples were observed. The four-sample
setting costs about 1.35 ms per mean app interval on this pair of runs.
It doubles measured missed scans. The user-visible tradeoff is cleaner
edges at the cost of more irregular presentation.

**Display audit.** At warp 4494, SurfaceFlinger repeated desired as
ready 1.571 ms before the host submitted. The native acquire was
3.616 ms after submit. Native and SurfaceFlinger presentation times
agreed exactly for the frame and both neighbors. The normal audit
rejected the row. The [bounded check](../platform/pacific/monado/service/ready_check.py)
omitted both adjacent intervals. The table uses 59.091 seconds of
matched history. The 76 missed scans came in 74 long intervals.
The largest excesses were pose to submit in 21 and the submission
residual in 18. Of 35 ready images, 33 were acquired before the
previous presentation. Native feedback over 59.995 seconds instead
counted 78 misses, 40.52 fresh pairs/s and 70.62 presentations/s.
The two additional misses were beyond the final SurfaceFlinger poll.

With temperature and time still available, run 294 then measured the
original 200,704 triangles at 1× with the same six iterations, culling
and 793 ripple groups. This was a ten-second check, **43.45 app fps**
and 43.21 fresh pairs/s over 9.997 seconds of native feedback. It
does not establish a sustained rate at this setting.

### Restore all geometry

At balanced grid 100 the meshes use the original 320 × 160 and
512 × 96 cells. With 4× MSAA, the full grid and all six material
iterations, run 295 missed the 37 fps target in every interval.
Its mean frame interval was 28.98 ms, about **1.95 ms over budget**.
The p95 gap was 38.3 ms and the maximum was 137.6 ms. All 135 GPU
clock samples were at 652.8 MHz. In 2,068 consecutive pairs, begin
to delivery averaged 22.200 ms, but GPU completion after delivery
averaged 28.409 ms. Waiting from delivery to the next prediction
grew to 6.372 ms. This is consistent with queue backpressure. The
completion span cannot identify how much time went into the resolve.

The [native cross-check](../platform/pacific/monado/service/HISTORY.md)
counted 58 missed scans over 59.995 seconds versus 57 in the SF polls.
It measured 34.49 fresh pairs/s and 70.96 presentations/s.

Run 296 changed the full-grid test to **1×**. All six windows passed
on both clocks. The mean interval fell from 28.981 to **23.655 ms**.
The p95 gap was 34.9 ms and the longest was 116 ms. All 134 sampled
clocks were at 652.8 MHz. The peak die sample in the matched minute
was 71.9 °C. A later 74.9 °C reading caused the runner to skip the
optional intermediate mesh probe.

In 2,534 adjacent intervals, begin to delivery was 21.986 ms.
Delivery to next prediction dropped to 1.200 ms and GPU completion
after delivery to 10.611 ms. The gain is consistent with less queue
backpressure. Sample count affects rasterization, storage, bandwidth
and resolve. The 5.33 ms difference is a change in frame interval.
It includes more than the cost of the resolve.

Native feedback covered 59.995 seconds. All 4,259 presentations
matched WSI. One SF row at 3071 repeated desired as ready. The
[WSI cross-check](../platform/pacific/monado/service/HISTORY.md)
excludes the two incident intervals from the SF comparison. The
native result retains both and gives **42.15 fresh pairs/s** and
**70.97 presentations/s**. Both analyses find 57 missed scans.
Of 56 long intervals, 29 had a ready image, 14 were dominated by
pose to submission, nine by the submission residual and four by
wake to pose. The 22 ready images that eventually displayed had
median target to latch of 10.897 ms versus 1.508 ms ordinarily.

### What to keep

* **Keep geometry at 1×.** The measured minimum reduction in source
  triangles is **zero**. Keep all 200,704 per eye, both moving meshes,
  the original ripple dispatch and all six procedural iterations.
  The sphere still uses back-face culling, and the room and vertex
  paths have been simplified. This does not imply unchanged hardware
  ALU counts or that a stock page will reach the same speed.
* **Use grid 45 at 4× for smoother edges.** This tested setting
  removes 159,840 triangles per eye (79.64%) and retains all material
  iterations. It is the first grid passing the 42-pose, per-pose
  coverage criterion at 4×. It is a sufficient performance reduction.
  The largest grid that sustains 37 fps at 4× remains undetermined.
* **For fewer misses, use 45 at 1×.** It had the fewest misses in
  these browser minutes but visible stair-stepping. The next display
  experiment should time the vsync wake source, runnable delay and
  exact latch for the 29 ready intervals in 296 while keeping the
  same 1× full mesh and wake hint. A single synthetic minute cannot
  establish long-term power, controller latency or moving-head comfort.

### How much detail survives?

The CPU [coverage sweep](../browser/pacific/samples/QUALITY.md)
checked integer grids 25 through 70 against the full mesh at 42 poses.
The first balanced grids below 3% coverage error on both objects were
41 at 4× and 43 at 1× for the aggregate measure. Requiring the same
limit at **every** tested pose raised those to 45 and 61 respectively.
These are geometric quality thresholds, independent of frame rate.

Run 291 captured 640 × 384 pre-distortion crops at 0, 1.25 and
3.5 seconds from both native eye textures, without performance scoring.
The FPS panel is excluded from foreground comparisons. Both eyes
matched byte for byte at each fixed pose as expected for this camera.
Compare the worst result across objects and poses with the full 4×
reference. IoU measures silhouette intersection over union.

| Mesh | Lowest IoU | Largest RGB mean absolute error (0–255) | Worst p95 boundary distance |
| --- | ---: | ---: | ---: |
| 45 at 1× | 96.06% | 3.83 | 3 px |
| 41 at 4× | 96.77% | 3.96 | 2.83 px |

Highlights and folds remained visible. The 1× samples showed more
stair-stepping along the red object's outline. On the green knot a
tiny opening between folds at time zero created a new interior edge.
Its nearest matching reference edge was 28 pixels away even though
only two pixels opened in the 1× image. Review moving edges through
the optics before choosing this quality level. The crop comparison
does not test timewarp or the distortion border.

One additional ten-second control used the 45 mesh at 1× with
`PACIFIC_ALU=1` and ordinary polling. Reducing the material loop by
five of six iterations yielded 34.86 app and 34.86 fresh frames/s,
70.72 presentations/s and 12 missed scans. It ran after the captures,
with different warmup and polling from 290. The control establishes
that even this reduction did not meet the target in that run. It
cannot measure a per-instruction cost. Keep the six-iteration material.

## Where the original 40 missed scans went

This is the 120-second **native DirectAHB** control. Chromium has a
different producer and more expensive rendering. Do not assign these
40 intervals to the browser. Classify the first delayed frame of each
long interval by excess over ordinary timings. A ready image has met
its own estimated target edge. An interval can span multiple scans.
The residual after submission excludes the warp's GPU duration.

| Trial | Wake to pose | Pose to submit | After submit | Ready | Missed scans |
| --- | ---: | ---: | ---: | ---: | ---: |
| 280 original hints | 2 | 24 | 7 | 7 | 40 |
| 284 add stage tracing | 2 | 35 | 10 | 11 | 59 |
| 286 restrict warp to CPUs 0–1 | 7 | 5 | 19 | 9 | 40 |
| 289 also prepare after retirement and trace SF and KGSL | 1 | 0 | 24 | 17 | 42 |
| 292 also defer selected producer submissions | 1 | 2 | 6 | 10 | 20 |

Trial 284 had 58 long intervals with one double miss. In 292 one
interval exceeded the phase bounds, so only 19 appear in the first
four columns. Its pose to submit took 15.820 ms. Command end alone
took 15.386 ms wall time and 0.329 ms thread CPU. Preserve the unknown
classification. These are observed stages with overlapping causes.

* In 284, 30 drops clustered in 83 warps that ran on CPUs 2–3 at
  307.2 MHz. Restricting [placement](../platform/pacific/monado/service/WARP-CPUS.md)
  reduced the pre-submit count. The original uninstrumented run had
  the same total of 40 as the restricted one.
* [Beginning the next command buffer early](../platform/pacific/monado/service/PREBEGIN.md)
  reduced displayed median pose to submit from 1.082 to 0.579 ms.
  One preparation ran past the next wake. No major faults were counted.
  One ordinary presentation in 286 and three in 289 lacked a stage
  record. Every delayed interval retained one.
* In [289's queue trace](../platform/pacific/monado/service/FLIGHT.md),
  8,619 warp submissions matched. Of 24 late residuals, dispatch was
  the largest delay in 14, ring wait in nine and retirement in one.
  The producer ran during the ring wait in 21 of the 24 cases, versus
  182 of 8,537 ordinary displays. In 17 it reached the ring just 29–75 µs
  before the pending higher-priority warp. Removing the measured overlap
  alone recovers enough margin in only two. Priority cannot reorder
  work that has already started.
* Four of 17 ready images targeted a later edge. Of the other 13,
  SurfaceFlinger spent over 5 ms runnable without running in ten, and
  slept throughout the period in three. Check the vsync wake source
  separately from thread scheduling. Faster draw calls alone do not
  guarantee scanout.

### Can a small delay improve delivery?

The [producer trial](../openxr/direct-ahb/GUARD.md) uses the
predicted OpenXR display time immediately before submitting on the
app queue. At 6.0–8.1 ms remaining it asks the kernel to wake the
producer with 5.8 ms remaining. Both eye buffers and synchronization
stay intact. This only applies to the timed DirectAHB Vulkan producer.

* The guard deferred 306 of 8,367 decisions. We retained 305 detailed
  records. In 285, the warp entered the kernel after the decision
  and reached dispatch before the producer. Of these, 284 entered during the actual sleep. The missing record allows
  285–286 total successes. Median actual delay was 2.146 ms versus
  1.716 requested. The worst sleep lasted 6.522 ms.
* Matched 8,614 submissions out of 8,619 active rows. Five ordinary
  displayed frames lacked stage records. All 20 long intervals retained
  queue evidence. Producer overlaps in late submission paths went from
  21 to four. SurfaceFlinger was runnable for over 5 ms in nine of
  the ten intervals with a ready image. The median was 9.416 ms.
* In the 119.044 s covered by display histories, measured presentation
  rose from 71.57 to 71.76/s and fresh images from 69.39 to 69.55/s.
  There were 19 unpresented warps and one skipped slot. The four
  30-second windows missed 8, 4, 4 and 4 scans. Median pose to present
  was 21.505 ms. Peak sampled temperature was 61.1 °C, versus 60.8
  in the control. These are single trials. A variable-duration browser
  workload would need a fresh estimate at the actual submission site.
  Sleeping the page's JS thread would affect a different queue.

## Limits and safety

All device checks used temporary RAM boots. Both boot partitions were
hashed before and after each run. Stock frequency and battery safeguards
remained active. The host sent an early-return request at the first sampled
85 °C crossing in a later workload in 283 (85.5 °C). Its incomplete
shader-loop test is excluded. On 285 a post-test reading of 83.6 °C
suppressed the next session. Temperatures are sparse hottest-die samples.
They do not measure skin temperature or establish thermal equilibrium.
Do not infer an ALU reduction from a changed invocation count or
interpret iterations as hardware instruction counts.
