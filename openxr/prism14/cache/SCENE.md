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
python3 -B cache/test_scene.py
```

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
