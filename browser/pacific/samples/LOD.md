# Lower tessellation as a WebGPU diagnostic

Pacific struggled to sustain the input selection benchmark even with a
smaller projection layer. Test whether reducing the geometry and
encoding overhead helps. These opt-in runs use the [original sample
fixture](README.md) and [response verification](MULTIVIEW.md). The
runner checks both pinned files before serving temporary edits through
CDP. No ZIP, APK or normal sample is changed.

Run with the standard ZIP and the browser's frame rate feature enabled.

```sh
page=webgpu/input-selection-benchmark.html
PACIFIC_PACKED=reference node cdp.mjs "$page"
PACIFIC_PACKED=lod-scene PACIFIC_SCALE=0.75 node cdp.mjs "$page"
for factor in 1 0.75 0.5
do
  PACIFIC_PACKED=lod-benchmark PACIFIC_SCALE=$factor node cdp.mjs "$page"
done
PACIFIC_PACKED=lod-benchmark PACIFIC_SCALE=0.75 PACIFIC_ENCODER=direct node cdp.mjs "$page"
python3 -B verify-corrections.py build/samples.zip
```

The two LOD modes render separate views. Three interactive readbacks
test nonuniform pixels in each XR slice and variation across eyes. The
benchmark keeps its fixed camera overrides and does no readbacks. A
successful diagnostic checks that the intended workload ran. Read
`checks.firstWindowFps` and `checks.holds68p4` separately for the first
two shapes against the Go's 72 Hz target. The sample text reports its
own result. These are modified workloads and cannot substitute for an
official score. Neither measures scanout or physical input latency.

* Reduce each parametric grid dimension to about one third. The first
  two meshes have 12,282 vertices, 23,808 triangles per eye and 97
  ripple workgroups. The default nine have 57,675 vertices, 111,904
  triangles per eye and 456 workgroups. Keep all shapes, original
  stress shaders, interactions, ripple animation and 4× MSAA.
* Update each visible mesh once. Encode compute and two eye passes
  into one GPU command buffer. Reuse identical material uniforms and
  share each instance transform across both passes.
* `bundle` caches one render bundle per eye until bindings, buffers,
  pipelines, offsets or element counts change. `direct` issues the same
  draw list into each pass. The observer counts executed draws,
  recorded and replayed bundles, submitted command buffers, buffer
  writes and compute dispatches. Callback times exclude the first ten
  rendered frames and include JavaScript instrumentation.
* The scale is per axis. Valid factors are 1, 0.75 (default), 0.5,
  0.375 and 0.25. Very low factors help locate a performance floor.
  Verify the actual dimensions in `packed.target`.

[Measure callback and submission latency at native size](QUEUE.md) with
controlled mesh and queue-depth settings.

See [quality controls](QUALITY.md) for per-axis grid, pattern and eye texture comparisons.
