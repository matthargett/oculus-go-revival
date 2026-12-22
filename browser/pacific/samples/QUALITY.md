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
