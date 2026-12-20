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

## Optional shadow rejection

Set `XR_SHADOW_CULL=1` together with `XR_RENDER_WIDTH` for a separate
shader experiment. The defaults leave the GLSL and WGSL untouched. Build
and verify with the same options. Check for `shadow_cull=1` at launch.

```sh
c++ -std=c++17 -O2 -Wall -Wextra -Werror scaling/test-shadow.cpp -o build/test-shadow
build/test-shadow
```

The scene evaluates up to eight volumetric chords per pixel. Each light
shares one ray basis and two reciprocal values among four casters. The
projection onto the cross product of ray and light gives a lower bound
on their separation. A second test bounds the shadow cap against the
ray segment. Only strict misses skip chord clipping. The surface pass
also rejects distant boxes using a bound on the original tilted supports
plus penumbra. The two light vectors and tilt are part of that bound.

The generator removes the unused foveation branches from these uniform
profiles. The WGSL bounce shader still reads the unit footprint from
the frame uniform so Dawn retains binding 0. Lighting, SSGI taps, floor
filter and reflection equations are unchanged. Shader variants still need
a visual comparison in both eyes and timings on the headset. More branches
can offset the reduction in arithmetic on a GPU.

The host test compares a single-precision model of the rejection formulas
with the reference intersections for 2.4 million synthetic volume queries
and 1.2 million box queries. It includes nearly parallel and perpendicular
rays. The test requires zero false rejections and less than 1 mm chord
length difference. The synthetic sample distribution does not estimate
a frame's rejection rate.

## Higher detail on the direct floor

See [mixed-rate floor shading](DETAIL.md) for per-output-pixel checker
footprints while keeping reflections and lighting at the source size.
