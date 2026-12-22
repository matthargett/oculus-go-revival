# Find the WebGPU benchmark's quality threshold

Use the [RAM guest](AUTOMATION.md), pinned sample archive and
[native-size harness](GPU-PASSES.md). These are modified diagnostic
workloads. Keep unmodified sample scores separate. The two first-load
objects, ripple, camera, shaders and two native 1280 × 1440 views are held
constant except for the controls named in each run.

```sh
page=webgpu/input-selection-benchmark.html
export PACIFIC_PACKED=lod-benchmark PACIFIC_SCALE=1 PACIFIC_ENCODER=bundle
export PACIFIC_MESH=original PACIFIC_QUEUE=two PACIFIC_XR_SETTLE=1
export PACIFIC_GPU_PASS=combined PACIFIC_XR_PRIME=2
PACIFIC_GRID=100 PACIFIC_ALU=6 node cdp.mjs "$page"
PACIFIC_GRID=48 PACIFIC_ALU=6 PACIFIC_SUSTAIN=60 node cdp.mjs "$page"
```

* `PACIFIC_GRID` takes an integer from 25 through 100. Scale each dimension
  of the 320 × 160 sphere and 512 × 96 knot independently to the nearest
  grid cell. Full size is 200,704 triangles per eye for the pair, excluding
  the room, controllers and UI. At 50% the pair uses 50,176 triangles.
  `sample.quality` includes exact vertex, triangle and compute group counts.
  Check `checks.meshes` and `checks.ripples`. These validate both indexed
  draws per replay and the initial compute dispatches.
* `PACIFIC_ALU` selects 1 through 6 iterations of the procedural surface
  pattern and divides by that count. `loopReduction` applies only to that
  loop. Measuring total ALU instructions requires a hardware counter.
* Leave either variable out to use 100 and 6 respectively. Compare
  neighboring integer grids under equivalent power and thermal conditions.
  Report each ten-second window and the full minute by XR and wall clocks.
  `checks.ok` checks execution. `minute.all37` requires all six windows to
  meet 37 fps on both clocks. XR callbacks alone do not measure scanout.

## Compare the actual eye textures separately

Use new directories and omit sustained timing and GPU profiling. Wait
for each run to exit before starting the next.

```sh
out=$(mktemp -d)
PACIFIC_GRID=100 PACIFIC_CAPTURE="$out/ref" node cdp.mjs "$page"
PACIFIC_GRID=48 PACIFIC_CAPTURE="$out/grid48" node cdp.mjs "$page"
node quality-compare.mjs "$out/ref" "$out/grid48"
```

This unscored path reads the same session's two RGBA8 array slices before
the browser takes back the texture. The 640 × 384 crop starts at (192,672)
and covers both objects at native pixel density. It freezes animation at
0, 1.25 and 3.5 seconds, including the ripple clock. The original benchmark
forces the same orthographic camera in both eyes. Equal slices are expected.
Use an interactive scene separately for disparity and head motion.

Compare the red and green foregrounds separately. Each mask requires its
channel to exceed both others by at least 12 code values. RGB mean absolute
error and RMS error are in 8-bit code values over each mask union. IoU is
the mask intersection divided by the union. Edge distances use nearest
boundary pixels in both directions. Report the worst of the three phases,
two objects and two eyes. Review the raw images alongside metrics, since
lighting and specular highlights can move color thresholds even without a
silhouette change. No readback timing contributes to a benchmark result.

## Specialize the room material

Set `PACIFIC_ROOM=analytic` with `combined` or `profile-combined`. The
textured cube room keeps original geometry, depth, normal interpolation,
texture gradients, lighting and emissive color. Only the 16,092-index
dielectric material at metallic 0 and roughness 1 qualifies. In that
case the GGX distribution is 1/π, the geometry term's k is 1/2 and the
specular term reduces to F / [π (1 + N·L) (1 + N·V)] using the source
clamps. For unit light and view vectors, V·H is √((1 + V·L)/2). The
reduction can change rounding and gives a finite result at V = −L where
the original half-vector is undefined. Check `sample.room.frames`.

## Measure single-sample cost

With a grid and the combined renderer, set `PACIFIC_AA=1` to disable the
sample's MSAA checkbox or `PACIFIC_AA=4` for the standard four samples.
The image dimensions stay fixed. Use a 4× reference and check the capture
manifest's `samples` and `modules` when comparing room or AA changes.
The aperture of a single coverage sample differs from 4× MSAA, so
inspect edges in motion before choosing a lower setting.

## Reduce work without freezing the view

Set `PACIFIC_ROOM=lean` with an explicit grid to combine the analytic
room shader with three other edits. Upload the normalized directional
light per eye and eliminate its interpolated vec3. Associate projection
and view transforms as P × (V × position) to avoid a matrix product in
each vertex shader. Preserve the original normal and second UV component
in the initialized animation buffer, avoiding a redundant 16-byte store
per updated vertex. The original mesh layout, view matrices, dynamic
ripple, per-fragment shading and pattern iterations remain active.
Roundoff may shift coverage along shared edges.

## Allocate triangles to the length of the knot

`PACIFIC_GEOMETRY=balanced` is an opt-in change to the grid and winding
state. The knot's centerline is long relative to its tube circumference.
Allocate up to 512 columns to the path before adding more rows around
the tube. Keep approximately the same pair triangle budget at each
`PACIFIC_GRID`, rounding each dimension to a whole cell. For the sphere,
use the sample's back-face culling option. Its minimum radius stays above
168 mm even at maximum ripple. The knot can invert because the peak 58 mm
displacement exceeds the 29–41 mm tube radius, so it stays two-sided.
`checks.cull` verifies both draw pipeline states on every replay.

### Predict silhouette coverage offline

Use Node and unzip with the original archive from `sources.lock`. To
reproduce the integer sweep and the unchanged grid-70 baseline, run

```sh
node projected.mjs build/samples.zip $(seq 25 45) 48 50 70 > coverage.jsonl
```

The test verifies the archive and runs the sample's indexed mesh builders.
It applies the ripple equations and X/Y rotations at 0, 1.25, 3.5 seconds,
then 39 phases spaced by √2/3 seconds from zero. Each projected pixel
gets one center sample and four rotated-grid samples. The reference is
the original two-sided grid at four samples. Compare fractional coverage
by accumulating absolute per-pixel differences and dividing by reference
coverage over all 42 phases. `worstPhase4Pct` and `worstPhase1Pct` give
the maximum of the individual phase errors. The winding check compares
nearest front and back depths with a 1 µm tolerance. This model omits
GPU rounding, exact hardware sample locations, color, the room and lens
distortion. It cannot measure a frame rate.

| Grid | Sphere cells | Knot cells | Triangles per eye | 4× coverage error, sphere / knot | 1× coverage error, sphere / knot |
| --- | --- | --- | ---: | --- | --- |
| 25 | 82 × 40 | 208 × 14 | 12,384 | 6.50% / 8.20% | 6.55% / 8.36% |
| 35 | 115 × 56 | 296 × 20 | 24,720 | 3.92% / 3.95% | 4.02% / 4.26% |
| 40 | 131 × 64 | 336 × 23 | 32,224 | 3.07% / 3.00% | 3.19% / 3.38% |
| 41 | 134 × 66 | 344 × 23 | 33,512 | 2.93% / 2.91% | 3.05% / 3.31% |
| 43 | 141 × 69 | 360 × 25 | 37,458 | 2.68% / 2.56% | 2.81% / 3.00% |
| 45 | 148 × 72 | 376 × 26 | 40,864 | 2.41% / 2.30% | 2.57% / 2.76% |
| 70 | 230 × 112 | 512 × 46 | 98,624 | 0.88% / 0.43% | 1.23% / 1.42% |

For context, scaling both axes uniformly to 70% gave 0.91% and 1.60%
coverage error at 4×. At balanced grid 41 with 4×, the worst individual
phase errors were 3.63% and 4.08%. Grid 45 with 4× reduced those maxima
to 2.97% and 2.82%. An aggregate threshold can hide visible outliers.

### Validate the actual device textures

Use the environment from the first example and run the captures separately
from all timing. Keep the same queue depth and `combined` in every run.

```sh
out=$(mktemp -d)
PACIFIC_GRID=100 PACIFIC_CAPTURE="$out/ref" node cdp.mjs "$page"
PACIFIC_GRID=41 PACIFIC_GEOMETRY=balanced PACIFIC_ROOM=lean PACIFIC_AA=4 \
    PACIFIC_CAPTURE="$out/g41" node cdp.mjs "$page"
PACIFIC_GRID=45 PACIFIC_GEOMETRY=balanced PACIFIC_ROOM=lean PACIFIC_AA=1 \
    PACIFIC_CAPTURE="$out/g45" node cdp.mjs "$page"
node quality-compare.mjs "$out/ref" "$out/g41"
node quality-compare.mjs "$out/ref" "$out/g45"
```

## Measure observer cost

Use `PACIFIC_OBSERVER=compact` with `PACIFIC_GPU_PASS=combined` on the
native benchmark. Leave the observer setting unset for the control.
Hold the renderer, scene, AA, queue limit, duration and tracing fixed.
This mode supports both the first ten seconds and `PACIFIC_SUSTAIN=60`.
Run capture and GPU query diagnostics separately.

The driver caches callback wrappers by session and callback identity,
rotates two rows of frame counters, keeps the first draw report intact
and reuses validated mesh counts on immutable bundles. It still counts
every callback, draw, stereo pair, queue submission and completion.
No callback is generated by the observer.

The ordinary host loop reads the sample summary every 300 ms. It
retrieves the timing report after scoring. The compact control allows
up to 2.5 s between active-window polls, or 750 ms in a minute test,
returning to 300 ms near warmup and score boundaries. Check
`observer.polls` in the final report. These intervals affect detection
of early exits. They do not enter the page's score calculation.
The option changes neither V8 flags nor garbage collection policy.

Run `node --test compact-observer.test.mjs` to compare callback
counts, measured windows, first and last draws, culling checks and
queue accounting with deterministic mock inputs.

## Reuse the stereo command list

With `PACIFIC_ROOM=lean`, add `PACIFIC_CPU=draws` to an otherwise
identical run. The renderer compares each active draw against its previous
row and replaces only changed rows. It compares uniform data without
per-instance callbacks and reuses the one-element bundle array per eye.
Swapping a pipeline, material or model binding, offset, count, index
type or vertex/index buffer invalidates both eye bundles. Changing an
eye's frame binding invalidates that eye. Matrix and material updates
still reach the device. No eye texture, pose or sub-image is cached.

The host check runs the pinned draw preparation and encoding methods
with a simulated device. Nine draws include two moving models. A changed
index offset every ninth frame approximates how often the statistics
display invalidated bundles in the device run. Five alternating pairs
of 50,000 frames after 1,000 warm-up frames each on Node 26.15 gave
median allocations of 11,152 and 958 bytes per frame and median time of
8.02 and 3.44 µs per frame. Each pair had identical upload, draw, bundle
record and replay counts. The figures cover these methods only. Compare
XR callback time and the long frame tail separately on the Go.

```sh
PACIFIC_CPU_BENCH=1 python3 -B verify-corrections.py build/samples.zip
```

## Keep discarded depth local

Use `PACIFIC_DEPTH=local` with a grid and `PACIFIC_GPU_PASS=combined`
or `profile-queue`. The default path stays unchanged. The override
applies to this two-pass benchmark in a 3DoF session. It rejects space
warp, view instancing, unexpected image sizes and bindings that indicate
they may consume submitted depth. Recheck this assumption on other builds.

The [pinned binding](https://github.com/chromium/chromium/blob/b8b3d567f935b5119cf60ac377e3b9cfcc8bc657/third_party/blink/renderer/modules/xr/xr_gpu_binding.idl)
has no `usesDepthValues` attribute. The sample treats an absent attribute
as a reason to request depth. Blink then
[allocates and acquires a static depth chain](https://github.com/chromium/chromium/blob/b8b3d567f935b5119cf60ac377e3b9cfcc8bc657/third_party/blink/renderer/modules/xr/xr_gpu_binding.cc#L155-L205).
[Frame end visits both chains and exports only color](https://github.com/chromium/chromium/blob/b8b3d567f935b5119cf60ac377e3b9cfcc8bc657/third_party/blink/renderer/modules/xr/xr_gpu_drawing_context.cc#L58-L93).
The [static chain encodes a clear and discard per layer and submits its own command buffer](https://github.com/chromium/chromium/blob/b8b3d567f935b5119cf60ac377e3b9cfcc8bc657/third_party/blink/renderer/modules/xr/xr_gpu_swap_chain.cc#L45-L155).
Removing the optional depth request avoids that Blink submission.
The driver may coalesce submissions. Do not infer a saved hardware job
or a specific time saving from the source alone.

The renderer keeps one native 1280 × 1440 `depth24plus` attachment.
Each pass clears depth to 1 and discards it before reuse. Depth tests,
material pipelines, stereo color targets, XR synchronization, and 1×
or 4× coverage remain intact. A capture records `depth` in
`capture.json`. Scored runs report `checks.depth` and `depth.views`.
The counter may advance between the score and the final CDP read.
For an isolated comparison keep geometry, AA, room, draw preparation,
queue policy and browser flags identical and compare both eye captures.

### Actual Go eye textures, RAM run 291

The sample's FPS digits and moving marker are green. They contaminated the
knot mask and reached the crop boundary. Exclude only the opaque panel at
x = 411–484, y = 330–383 in the 640 × 384 crop. The original readbacks
and their hashes stay intact. The comparison still rejects a shape touching
any other crop boundary.

Both candidates kept all six pattern iterations, the ripple pass, full
native eye dimensions and the textured room. The reference used grid 100
and 4× MSAA. These are the minimum color-mask IoU and maximum per-image
errors across both eyes and three animation phases.

| Grid and sampling | Shape | IoU | RGB MAE / 255 | Edge p95, px | Maximum edge, px |
| --- | --- | ---: | ---: | ---: | ---: |
| 45, 1× | Sphere | 96.06% | 2.32 | 3.00 | 7.28 |
| 45, 1× | Knot | 96.59% | 3.83 | 2.00 | 28.16 |
| 41, 4× | Sphere | 96.77% | 2.75 | 2.83 | 8.06 |
| 41, 4× | Knot | 97.10% | 3.96 | 2.24 | 27.17 |

At time zero the 1× knot exposes two room-colored pixels between folds
at (454,202) and (455,203). The 4× reference resolves a partially covered
gap there, leaving its green mask connected. An isolated new inner edge
can be 28 pixels from the nearest reference boundary even though the gap
covers only two pixels. Single-sample edges also look more jagged on the
sphere. Both eyes matched byte for byte at each phase, as expected with
this fixed benchmark camera. These readbacks cannot assess head motion or
stereo disparity.

With the common environment at the top of this page, use fresh directories
and leave timing and compact observation off for the comparison.

```sh
out=$(mktemp -d)
PACIFIC_GRID=100 PACIFIC_CAPTURE="$out/ref" node cdp.mjs "$page"
for pair in 45/1 41/4
do
  grid=${pair%/*}
  PACIFIC_GRID="$grid" PACIFIC_GEOMETRY=balanced PACIFIC_ROOM=lean \
    PACIFIC_CPU=draws PACIFIC_DEPTH=local PACIFIC_AA="${pair#*/}" \
    PACIFIC_CAPTURE="$out/g$grid" node cdp.mjs "$page"
  node quality-compare.mjs "$out/ref" "$out/g$grid"
done
```
