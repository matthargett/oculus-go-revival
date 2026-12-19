# Prism 14 uniform render scale

The original 1280×1440 diagnostic spent 70.85 ms of a 78.32 ms Vulkan GPU
draw in the scene pass on [boot 152](../timing/README.md). A 36 Hz app has
27.78 ms per submission, sharing the GPU with the compositor. This build
option reduces the number of shaded pixels without changing the scene.

In the [private build directory](../README.md#host-build), keep the same
environment through verification. Build all three clients together.

```sh
python3 -B scaling/test.py
export XR_RENDER_WIDTH=576 XR_GPU=1
unset XR_EYE_WIDTH
./build.sh
./clients.sh
./verify.sh
```

* Without either width option, clients retain the original native diagnostic.
  Set `XR_RENDER_WIDTH=1280` to instrument native shading as a control.
* `XR_RENDER_WIDTH` sets the scene and lighting width per eye, from 320 to
  1280 in steps of 16. Height follows the 8:9 aspect ratio. Each pass uses
  its own two-layer texture. The default eye swapchains stay at 1280×1440.
* For a separate bandwidth experiment set `XR_EYE_WIDTH=768` before
  rebuilding the clients to request **768×864 swapchains**. The value must
  be a multiple of 128, at least the requested render width, and at most 1280.
  Lowering the eye size reduces resolve traffic and texture storage. The
  compositor still draws the entire display. A smaller eye fails the native
  readback criterion by design. Keep the two tests separate.
* The same package IDs and APK filenames are reused for every build. Save
  each build separately and check the `eye=` and `source=` log before
  comparing runs. Neither the filenames nor panel dimensions determine the
  actual scene resolution.

| Render width | Source per eye | Fraction of native pixels |
|---:|---:|---:|
| 448 | 448×504 | 12.25% |
| 512 | 512×576 | 16% |
| 576 | 576×648 | 20.25% |
| 640 | 640×720 | 25% |
| 1280 | 1280×1440 | 100% |

The original GLSL and WGSL, multiview passes, six SSGI samples, two lights,
shadows, reflections and checkerboard footprint filter stay intact. Each
pass covers its target with one triangle. Conventional MSAA would sample
that triangle's coverage while the visible geometry is calculated inside
the fragment shader. Keep a single sample, use linear reconstruction and
disable the nonuniform foveation map. Smaller sources look softer and can
alias fine geometry. Linear reconstruction cannot restore lost detail.

## Measuring submission cadence

Save one continuous process-filtered log per launch, including startup, and
run `python3 -B scaling/summary.py LOG...`. `XR_CLIENT` times returns from
successful projection submissions with a monotonic clock. A frame with no
layer resets the counters. After 12 warm-up frames each 24-frame window
reports elapsed time, median, nearest-rank p95 and maximum interval. The
summary divides submission count by total time, rejects gaps and reports
the worst window p95. An incomplete trailing window is excluded.

`XR_GPU=1` adds [delayed GPU measurements](../timing/README.md).
Dawn only reports a total. The parser weights each measurement by the valid
query count. Use `XR_GPU=0` when confirming sustained pacing. Compare the
same pose, refresh, thermal conditions and compositor mode for several
minutes, increasing source width until the budget is missed. Inspect both
eyes, motion and the floor at shallow angles. Measure actual panel scans
and warp cadence separately. A fast return from xrEndFrame can precede GPU
completion, a compositor drop or a repeated frame.
