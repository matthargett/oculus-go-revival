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
