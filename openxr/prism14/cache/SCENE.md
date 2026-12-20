# Optional two-pass Vulkan scene replay

Replaying native multiview commands left the first eye stale on the
tested A530. Both ordinary and simultaneous-use command buffers failed
the paired capture check despite passing static checks. The default
producer keeps native multiview and records fresh commands each frame.

To test producer replay alongside [warp replay](README.md), set
`PACIFIC_VK_SPLIT_REPLAY=1` before building the clients and verifying
the APKs. Run `python3 -B cache/test_scene.py` as well. This setting
changes only the Vulkan producer. It is incompatible with per-API
fault probes and GPU timers. It does not enable Vulkan multiview.
Disable this mode before selecting native multiview.

The replay producer records two scene passes, two lighting passes
and two resolves. The first four passes use separate 2D attachment
views of each two-layer image. Shaders sample the original array and
select the layer with an eye-specific uniform. A slot is indexed by
left-eye image. A changed right-eye image invalidates the recording.
Wait for the slot fence before recording again or updating either
256-byte dynamic uniform range. All poses and animation constants
are written for both eyes on every frame.

Check XR_REPLAY scene and warp counts separately, measure actual
presentation timing and run both static and chronological eye checks.
Keep private APKs, raw frames and calibration files local.

## Native multiview with one eye per subpass

On the Adreno 530 with the Pixel Vulkan 1.1.87 driver, the first replay
of a render pass using view mask 3 leaves layer 0 stale. In a diagnostic
capture, each intermediate target's color and flag addresses advanced
one array pitch during the first execution. Reusing the recording left
the left eye motionless even as the right eye continued to animate.

To try an alternative on this device, set the following variables before
building the clients and verifying the APKs.

```sh
export PACIFIC_VK_SPLIT_REPLAY=0 PACIFIC_VK_SUBPASS_REPLAY=1
python3 -B cache/test_scene.py
```

The scene and lighting render passes each use the original array
attachment and two Vulkan multiview subpasses. View masks 1 then 2 keep
each subpass on a fixed layer. Each subpass has its own compatible
pipeline and binds all state again. Both read a single frame uniform
through `gl_ViewIndex` in the fragment shader, without a flat vertex
varying for the eye. The two full-size resolves read separate uniforms.
This takes two draws per intermediate. It does not restore reliable
single-draw mask-3 replay on the affected driver.

Set all scene replay options to 0 to restore the default producer. As with
split replay, use chronological captures of both eyes. A single stereo
pair and an app frame-rate counter can both look correct with a frozen
first eye.

## Opt-in single draw with an unused first layer

The Pixel driver writes new target addresses for the views after the
first. To try native single-draw replay while keeping both real eyes
on those views, export the following before building and verifying.

```sh
export PACIFIC_VK_SPLIT_REPLAY=0 PACIFIC_VK_SUBPASS_REPLAY=0
export PACIFIC_VK_SPARE_REPLAY=1
unset PACIFIC_VK_STEREO_TEST
python3 -B cache/test_scene.py
python3 -B cache/test_stereo.py
```

With this option, building and verifying the app automatically selects
the [hidden stereo check](STEREO.md). The log must show either three
passing submissions or the verified fresh-command fallback. Use an
explicit `PACIFIC_VK_STEREO_TEST=0` only to reproduce the earlier
unguarded bench control.

Both intermediate passes use view mask 7. The vertex shader clips view
0 and the fragment shader reads `gl_ViewIndex` directly. A right
shift by one maps the active views 1 and 2 to eye indices 0 and 1.
The earlier clamped subtraction failed on the Pixel shader compiler.
Only layers 1 and 2 are in the sampled array view, so the clipped
layer can remain undefined. The two full-size output images, sampling
equations and per-slot fences are unchanged. Startup rejects devices
with fewer than three multiview views or array layers.

Each intermediate has one more RGBA8 layer. At 640 × 720 the two
extra layers contain 3,686,400 bytes of texels. The driver may pad
the allocation. `XR_SPARE` compares actual image allocation sizes to
an otherwise identical two-layer configuration without allocating a
second pair. It reports both intermediate allocations together and
the exact difference in bytes. This excludes host bookkeeping and
any internal image-view metadata.

Check motion, disparity and presentation timings on every new driver.
A single draw does not guarantee fewer GPU invocations. If replay
starts on the last view, it may shade that view twice. Use
`PACIFIC_VK_SPARE_REPLAY=0` to disable this experiment.

See the [optional diagnostic](MRT.md) for the controlled replay comparison.

## Intermediate multisampling controls

To compare sample counts without changing eye resolution, shading
equations or replay strategy, use the [host build](../README.md#host-build)
and export the same settings for building and verification.

```sh
export USE_VK=1 USE_IMU=1 PACIFIC_WARP=1 PACIFIC_VK_REPLAY=1
export PACIFIC_FAST_WARP=1 PACIFIC_GRID=1 PACIFIC_GRID_ANCHOR=1
export PACIFIC_GRID_LEAD_US=9000 PACIFIC_FRAME_HISTORY=1
export PACIFIC_APP_HZ=36 PACIFIC_EYE_BUFFERS=2 PACIFIC_PANEL_NATIVE=1
export PACIFIC_VK_SPLIT_REPLAY=0 PACIFIC_VK_SPARE_REPLAY=0
export PACIFIC_VK_SUBPASS_REPLAY=1
export XR_RENDER_WIDTH=640 XR_SHADOW_CULL=1 XR_DETAIL=1 XR_BEAM_LOD=1
unset PACIFIC_VK_STEREO_TEST XR_EYE_WIDTH XR_GPU PACIFIC_VK_FAULTS PACIFIC_VK_MRT_PROBE PACIFIC_PACKET_PROBE
export PACIFIC_VK_SAMPLES=1 PACIFIC_VK_SAMPLE_RATE=0
python3 -B cache/test_msaa.py
./build.sh
./clients.sh
./verify.sh
```

Save the Vulkan APK separately. Repeat the client build and verification
with `PACIFIC_VK_SAMPLES=2`, then `4`. Unset both sample variables to
restore the standard producer. Keep the runtime, scene resolution,
refresh rate, votes and thermal conditions fixed. Use strict motion
checks on chronological captures of both eyes and compare actual
presentations, skipped source IDs and pose age.

Both scene and bounce use paired multiview subpasses with masks 1 and 2.
The 2× and 4× cases share one transient multisampled color attachment.
An explicit barrier before each use orders writes across passes and
submissions. Hardware resolves directly into the original sampleable
array images. Both final 1280 × 1440 eye outputs remain single-sampled.

The `XR_MSAA` startup record is authoritative for the intermediate
passes. The ordinary `eye=` log reports the final output sample count.
The driver must support the requested sample count on the framebuffer
and with the actual format, usage and tiling. A failed check stops the
test. Do not count it as a slower run or substitute another sample count.
The logged scratch allocation is a memory requirement. A lazy allocation
can use less physical memory.

Prism shades a fullscreen triangle. More coverage samples alone need
not improve procedural silhouettes. To test actual shading at multiple
sample positions, set `PACIFIC_VK_SAMPLE_RATE=1` with 2× or 4×.
This requires the sample-rate shading feature, requests a minimum
shading fraction of one and marks the intermediate UV inputs as
sample-interpolated. Separate these results from coverage-only timing.

## Optional Vulkan resolve experiment

This experiment depends on the Prism scaling, shadow and checkerboard
detail changes in `codex/prism-detail` (7e1b8da). Merge that branch
or use the integration tree containing those changes before selecting
a resolve mode. The host tests can run on the replay branch alone.
The client build checks for the generated eye-resolution floor shader
and rejects the original resampling-only resolve.

Use the GLSL generated by `openxr/prism14/scaling/detail.py` in the
client build. Keep the source in `openxr/scene/resolve.glsl` unchanged.
The normal build stages `scaling/client.py`, `scaling/shadow.py` and
`scaling/detail.py` before `cache/scene.py` and `cache/resolve.py`.


At 640 × 720 per eye, the two full-size 1280 × 1440 resolves cover
twice as many pixels as the combined scene and bounce draws. The
full-resolution floor shader constructs a ray by mixing the eye's field
of view bounds and rotating the result. That ray is affine in screen
coordinates. The fullscreen triangle has constant clip W, so it can
interpolate the same unnormalized ray from three vertices. The
perspective divide at the floor intersection, screen derivatives, grout
filter, depth gating, lighting and reflection remain in the fragment stage.

For a controlled comparison enable `XR_RENDER_WIDTH=640 XR_DETAIL=1`
and `XR_SHADOW_CULL=1` in the normal paired or spare-layer replay
build. Keep the default 1280 × 1440 outputs and hardware viewport.
Run `python3 -B cache/test_resolve.py`, then vary `PACIFIC_VK_RESOLVE`
when building and verifying the clients.

* Unset uses the ordinary fragment shader.
* `ray` interpolates the unnormalized ray and retains the UV varying.
* `pixel` replaces only the UV varying with normalized pixel coordinates.
* `both` combines the two changes.

Check both eye images and motion across time. Compare timing at the same
clock and temperature. A faster fragment shader can still increase
varying traffic. Treat both kinds of work as part of the comparison.

### Compare both resolves without timing overhead

Set `PACIFIC_VK_STEREO_TEST=1`, `PACIFIC_VK_RESOLVE=both` and
`PACIFIC_VK_RESOLVE_COMPARE=1` for a separate diagnostic build. Keep
the same paired or spare-layer choice and detail settings. Disable
multisample and MRT diagnostics. Rebuild and verify the clients.

Before the first visible frame the diagnostic runs the stereo startup
guard, then supplies two asymmetric sets of synthetic orientations,
eye positions and frustum bounds. Each eye renders the original and
modified resolve against the exact same bounce layer. Both use the same
linear sampler, full-size viewport, private 1280 × 1440 RGBA8 attachment
and framebuffer. A transfer copies each result before reuse. After the
fence, the CPU compares all pixels, deletes staging and image storage
and releases the extra pipeline. No headset pose or external image is
used for this test. The log contains aggregate errors only.

Expect four `XR_RESOLVE_DIFF` rows followed by `done`. Each row should
show 1,843,200 pixels. The `changed` count includes any channel change,
`alpha` counts alpha mismatches, and `gt1` and `gt4` count pixels with
any RGB channel differing by more than 1 or 4 code values. `peak` is
the maximum absolute RGB channel difference. Divide `sum` by three
times `pixels` for mean absolute RGB error. Use `squares` in the same
formula and take the square root for RMS error. Empty contrast or
mismatched alpha fails startup. Inspect RGB errors separately. Even
algebraically equivalent interpolation can round differently.

Use this diagnostic only for validation. Unset
`PACIFIC_VK_RESOLVE_COMPARE` in timing builds. The additional allocation
is approximately 21.1 MiB before padding. The full readback and CPU
comparison run at startup only. The separate stereo guard uses 48 bytes
of readback data.

### On-device comparison

One Adreno 530 run on the 4.4 RAM kernel with Android 14 and the
Pixel Vulkan 1.1.87 driver compared the two resolves with mask 7.
The source was 640 × 720 per eye and the comparison target was
1280 × 1440. All four inputs had asymmetric frusta. Each result below
covers 1,843,200 RGBA8 pixels.

| Pose | Eye | Changed pixels | Largest RGB difference | Alpha mismatches |
| --- | --- | ---: | ---: | ---: |
| 0 | Left | 3,312 | 1 | 0 |
| 0 | Right | 2,862 | 1 | 0 |
| 1 | Left | 6,000 | 1 | 0 |
| 1 | Right | 4,551 | 1 | 0 |

Of 7,372,800 pixels, 99.773% matched exactly. RGB mean absolute error
was 0.000774 and RMS error was 0.027815 on a 0–255 scale. No channel
differed by more than one code value. The comparison took 1.291 s at
startup and used a 14,745,600-byte staging allocation and a
7,421,952-byte image. This test precedes timewarp. It covers two
synthetic poses and cannot establish equivalence for every camera pose.
