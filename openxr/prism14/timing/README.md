# Account for Prism frame time on Pacific

The runtime's display line reports Android's requested pacing. On this
guest that can be 36 Hz while the panel scans at 72 Hz. Neither reading
counts how many frames the app actually finishes.

## Reproduce a comparison

Use a private copy and the [host build setup](../README.md#host-build).
First run ordinary clients against the instrumented runtime. Repeat with
GPU queries enabled and check whether the queries themselves alter timing.

```sh
export USE_IMU=1 XR_PERF=1 XR_GPU=0
python3 -B timing/test.py
./build.sh
./clients.sh
./verify.sh
./default-runtime.sh
```

Use `USE_IMU=0` to measure the fixed viewer. For the second run, build
the clients in another fresh copy with `XR_GPU=1`. Keep the same signing
keys. Both timing flags default to 0. The scripts generate modified copies
under `build/profile` and `clients/profile`, leaving the original renderer,
shaders, resolution, loader and render settings unchanged.

Use the [default provider](../DEFAULT-RUNTIME.md) only in the dedicated
RAM lab. Supply the signed five-package set with the matching runtime.
Wait for the first eye check and a focused window. Leave each scene running
for at least 15 seconds before taking a screen capture. Capture the full
guest log including `XR_PERF`, `XR_TIMER` and `XR_DRAW`. Keep startup, app
switches and screen captures out of the steady-state sample.

## Reading the results

The three clients wait, render and end each frame on one thread. This
diagnostic relies on that ordering. After 12 warm-up frames each window
contains 24 consecutive frames. Durations are microseconds unless the
field says otherwise.

* `XR_PERF` measures successful returns from `xrEndFrame`. The mean,
  median, nearest-rank p95 and max describe the interval between returns.
  FPS is the number of returns divided by elapsed monotonic time. A failed
  or empty submission resets the window.
* `gap` covers the event loop before the next wait. `wait` covers
  `xrWaitFrame`. `app` covers the period from its return through view
  location, image acquisition, rendering and release. `end` covers
  `xrEndFrame` including composition and presentation. These four means
  sum to the interval, subject to rounding.
* Other fields overlap those intervals. `cpu` and `proc` count CPU time
  for the render thread and the whole application. `pose` times motion
  queries. `late` is return time minus predicted display time. It cannot
  measure photon latency. `mono_ms` is the ending monotonic timestamp.
* Vulkan reports eye ownership waits in `eye`, compositor fence wait and
  command reset in `fence`, window acquisition in `acquire`, queue
  submission in `submit` and queue presentation in `present`. GLES and
  Dawn report EGL surface switches in `bind` and `restore`, and
  `eglSwapBuffers` in `present`. A long wait can reflect earlier GPU work
  or compositor backpressure. It cannot by itself identify the cause.
* `XR_DRAW` reports client draw wall and thread CPU times. Dawn measures
  its queue submission only. `XR_TIMER` reports query support. A missing
  GPU duration is -1. `gpu_n` counts valid results. `pending` and
  `invalid` count unavailable and rejected measurements. Queries are read
  on later frames, so GPU and CPU windows are offset.
* Vulkan reads four bottom-of-pipe timestamps per draw after the client's
  existing slot fence. It applies the queue's valid timestamp bits and
  device period. GLES uses EXT disjoint elapsed queries with an eight-slot
  ring. Dawn times the whole GLES submission. The other two report scene,
  lighting and resolve segments. The GPU ranges exclude the runtime
  compositor. They can include dependencies and driver overhead. Query
  commands can perturb tiling. No new GPU waits are added.

Run `sh timing/sample.sh` in the RAM shell if the matching read-only sysfs
nodes exist there. Its nine samples cover eight seconds. Compare
`mdss` (recent completion rate), `panel` (configured refresh) and
`busy` (last KGSL busy/total window). The kernel updates both rate
windows over at least one second. `byclock` contains cumulative GPU busy
time by frequency, in the order printed by `clocks`. Compare successive
snapshots, skipping resets and missing counters. The sample covers the
whole GPU, including other apps and SurfaceFlinger. Avoid attributing its
full cost to Prism.

## Pacific EVT measurements

On boot 152 Android was allowing 36 Hz to apps on a panel with one
72 Hz mode. Changing both user refresh rate votes to 72.0 in the
disposable guest changed the app reading to 72 Hz without changing the
physical mode. All three instrumented clients passed the full-eye check.
The tracker was absent from this trial. The guest ran the original
Prism scene at 1280×1440 per eye with foveation disabled.

| Client | Sample frames | Posts/s | GPU draw ms | Scene ms | Lighting ms | Resolve ms | Process CPU ms |
| --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| Vulkan | 72 | 12.619 | 78.32 | 70.85 | 6.35 | 1.13 | 2.56 |
| GLES | 72 | 13.377 | 72.23 | 64.97 | 6.17 | 1.09 | 2.93 |
| Dawn on GLES | 96 | 12.520 | 77.05 | — | — | — | 4.97 |

These are complete 24-frame windows before returning to Cinema. They
exclude 12 warm-up frames per Activity and include the cost of queries.
GLES and Vulkan time three passes. The Dawn query surrounds the full
draw. KGSL reported 652.8 MHz and nearly full utilization in active
samples. Vulkan's XR frame wait averaged 4 µs. Its 77.55 ms presentation
call overlapped GPU execution. Adding those times together would
double-count work. The first optimization target is the main scene
pass. These samples cover seconds and cannot establish thermal behavior.
