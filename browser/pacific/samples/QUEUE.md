# Is queue depth limiting WebXR input selection?

The ordinary runner tests the page as served. This **diagnostic variant**
groups compute and stereo rendering into one submission. Use the pinned stock
ZIP and the CDP setup in README.md. These are separate sessions, each with its
own five-second warmup and first ten-second scoring window.

```sh
export PACIFIC_PACKED=lod-benchmark PACIFIC_SCALE=1
export PACIFIC_ENCODER=direct PACIFIC_MESH=original
for q in normal timed two one
do
    PACIFIC_QUEUE=$q node cdp.mjs webgpu/input-selection-benchmark.html >"queue-$q.json"
done
```

* `original` keeps the original grids and 793 first-dispatch workgroups over
  two visible ripple meshes. `lod` reduces that work to 97 groups. Both retain
  4× MSAA, ripple shaders, the page's score and two 1280×1440 array slices.
  `PACIFIC_ENCODER=bundle` also measures render bundle recording and replay.
* `normal` requests new frames normally. `timed` adds a completion promise per
  submit. `one` and `two` additionally defer requesting the next XR callback
  until there is room in the corresponding queue. Every delivered frame gets
  a fresh pose. No benchmark run performs diagnostic readbacks.
* `packed.timing` reports JS callback time, start-to-start interval and
  submission-to-`onSubmittedWorkDone` callback time in milliseconds. The
  latter includes browser processing and JS scheduling. It cannot isolate GPU
  execution or measure display latency. The peak number of outstanding promises
  covers the whole session. Percentiles cover the first scored load.
* `checks.ok` means the workload ran and passed structural checks. Inspect
  `holds37` and `holds68p4` separately for throughput. 68.4 is 95% of 72 Hz.
  Use `lod-scene` with normal scheduling for interactive pixel checks.

## Go observations

Android 14, Monado, ChromePublic 162, native size. Each row is one run.
Figures count immersive callbacks per second, independent of display refresh.

| Workload | First window fps | Stereo callbacks |
| --- | ---: | ---: |
| Stock page | 18.08 | 254 |
| Grouped, reduced grid, bundles | 19.05 | 267 |
| Grouped, reduced grid, direct | 18.77 | 274 |
| Grouped, original grid, direct | 18.90 | 279 |
| Same with two outstanding submissions | 19.02 | 275 |

The two-deep run resolved 275 of 275 promises with a peak of two. During
the first scored load, median / p95 callback JS was 2.9 / 11.2 ms, completion
time 44.1 / 65.8 ms and callback spacing 52.9 / 67.2 ms. The completion
interval overlaps other work. Do not add these times. Reduced geometry,
bundle caching and the two-deep cap all fell well short of 37 fps. Separate
GPU timestamps and compositor waits are needed to attribute the remaining
interval. Leave defaults unchanged.

Run `node --test queue.test.mjs` and
`python3 verify-corrections.py /path/to/samples.zip` to check scheduling,
the observer through warmup and the digest-pinned rewrites.

## Does a third slot restore overlap?

For the native combined renderer, change only the maximum number
of outstanding completion promises. Compare both runs at the same
quality, power and tracing settings. No default changes.

```sh
export PACIFIC_PACKED=lod-benchmark PACIFIC_SCALE=1 PACIFIC_ENCODER=bundle
export PACIFIC_MESH=original PACIFIC_GPU_PASS=combined PACIFIC_XR_PRIME=2
for depth in two three
do
    PACIFIC_QUEUE=$depth PACIFIC_SUSTAIN=60 node cdp.mjs webgpu/input-selection-benchmark.html > "$depth.log"
done
```

Omit `PACIFIC_SUSTAIN` for the 10-second control. The ceiling is three,
including warmup. Check `packed.timing.peak` against the selected ceiling.
The minute report also includes the variant, queue limit and peak. Even
if throughput increases, compare compositor source age and missed scans
before accepting more outstanding work.
