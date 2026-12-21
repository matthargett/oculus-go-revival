# Ordered layers on the Android 14 test guest

The original adapter advertised one stereo projection and rejected
quads. This optional build supports up to 16 ordered core OpenXR layers.
An application can put a projection in front of some quads and behind
others, select each quad's eye visibility, submit a cropped subimage and
use either straight or premultiplied source alpha.

## Build and check

Use the usual [prerequisites](README.md) and the guest's loader build.
From this directory in a warp-enabled configuration, with capture
instrumentation off, run the following.

```sh
USE_VK=1 PACIFIC_WARP=1 PACIFIC_GL_SRGB=1 PACIFIC_ORDERED=1 bash build.sh
for api in gles vulkan; do
    LAYER_TEST_API=34 bash ../layer-test/build.sh "$api" array
done
```

Omit `array` to build the two single-slice variants. The target 34
manifest avoids a deprecated target SDK warning over the guest
framebuffer. The client binaries still use API 25 symbols.

Install this runtime in the temporary guest. Run each test via the
Khronos loader from the matching APK in `../layer-test/build` and
capture an unoccluded raw Android screencap with the viewer stationary.
For the array test, verify `LayerCheck` reports rejection of 17 layers with
`XR_ERROR_LAYER_LIMIT_EXCEEDED`, followed by a successful 16-layer
submission. Verify `XR_ORDERED` in the runtime log. Run

```sh
python3 -B check_ordered.py "$PACIFIC_MESH" layers-array.raw layers-vk-array.raw
```

The checker inverts the headset's private optical calibration. Its 78
probes cover both eyes, tile colors, asymmetric white caps, eye-specific
markers and background gaps. The array test fills unused quad cells
with green so a wrong slice is visible. The darker half of each grid
checks that the second projection darkens only earlier quads. A dialog
or another surface over the grid invalidates the test.

## Curved layers and the browser

Android Chromium checks for
[three OpenXR extensions](https://github.com/chromium/chromium/blob/b8b3d567f935b5119cf60ac377e3b9cfcc8bc657/device/vr/openxr/openxr_extension_helper.cc#L113-L118)
before enabling WebXR Layers. Enable the optional cylinder, equirect2 and
cube renderers with `PACIFIC_CURVED=1` alongside `PACIFIC_ORDERED=1`.
Rebuild both test clients with `curved` in place of `array`. The sky
uses six faces with the background color only on the negative Z face.
Two tiles in the right half of the grid use a cylinder and a finite
sphere. Their chosen radii and angles place the probes at the same colors
as the original grid. Run the same checker with both curved captures.

On the Go, the following raw Android 14 guest captures passed. The
worst error is in 8-bit channel values. Both clients rejected 17 layers
with result -24 before submitting the 16-layer frame.

| Test | GLES | Vulkan 2 binding | Worst channel error, GLES / Vulkan |
|---|---|---|---|
| Two projections and 14 quads, two-slice static images | 78/78 | 78/78 | 3 / 2 |
| Cube, projection, cylinder, equirect2 and 12 quads | 78/78 | 78/78 | 3 / 2 |

These native checks cover selected points of a forward-facing view.
They do not prove every cube direction, arbitrary rotations or that a
browser exposes a corresponding WebGPU API.

Two Chromium startup failures were independent of WebXR permission.

1. Chromium's EGL context returned config ID zero. For this case the
   runtime now finds an ES3 RGBA8888 window and pbuffer config with no
   MSAA and verifies that a context sharing the application's objects
   can be created. The guest selected config ID 9.
2. Chromium [scales its viewport](https://github.com/chromium/chromium/blob/b8b3d567f935b5119cf60ac377e3b9cfcc8bc657/device/vr/openxr/openxr_view_configuration.cc#L73-L145)
   using the maximum *per-view* rectangle. Advertising the full 2560
   pixel width per view led to a 1.5× scale and a 3840 × 2160 packed
   sRGB swapchain request rejected with `XR_ERROR_FEATURE_UNSUPPORTED`.
   Limiting each view to 1280 pixels across allowed a 2560 × 1440
   packed sRGB swapchain, focus and multiple submitted frames.

A separate media request for 4096 × 2048 exposed an
[unconditional Chromium check](https://github.com/chromium/chromium/blob/b8b3d567f935b5119cf60ac377e3b9cfcc8bc657/device/vr/openxr/openxr_graphics_binding.cc#L627-L645)
that terminated the process on failure. The ordered build now accepts
this width for a single slice and face up to 2048 high. Each RGBA8
image at this size costs 32 MiB before driver overhead.

## Scope

The original direct path remains available for one opaque non-array
stereo projection. The ordered path renders a 1280 × 1440 intermediate
per eye, then reuses that pair for rotational timewarp. It holds the
source images under the warp ownership rules. Vulkan rendering tracks
both the composition submission and later warp reads. This extra pass
costs memory and bandwidth, and can affect timing.

The test guest supports one- and two-slice color swapchains, including
static images. Vulkan uses image views per slice. GLES uses immutable
storage and requires OES or EXT texture views for a two-slice image.
The test guest requires one sample and one mip level. Six faces are
accepted only for square, single-slice cube maps. Depth swapchains
remain unsupported.
A passing capture checks the specified pixels at one instant.
It does not measure scanout latency, tracking or visual stability.

Optional `PACIFIC_STARTUP_TRACE=1` logs the first five results per
traced function and failures, plus swapchain parameters and reference
space types. Omit it for timing tests. No client package names, action
paths or image contents are recorded by this trace.


Use `PACIFIC_LAYER_TRACE=1` to log `XR_LAYER_TRACE` after successful
frame submission, once per distinct combination of counts per type in
a session. This records accepted submissions, including an empty frame.
It does not establish display timing or prove pixel output. Check the
raw captures separately.

`PACIFIC_KEY_TEST=1` enables a diagnostic that uses the focused Android
child surface to drive the right simple-controller Select action. It
accepts Button A, D-pad Center and Enter if dispatched to that surface.
The Chrome host did not deliver our injected keys there. A screen tap
did reach the child. To repeat the guest test with an active immersive
session, check `dumpsys window displays` for `XrHostActivity` as the
current focus and only then invoke `cmd input tap 1280 720`.

In the Go guest, WebGL input-selection, WebGPU input-selection and
quad-select each reported one `selectstart`, `select`, `selectend`
sequence following the native `XR_KEY_TEST select=true` and
`select=false` transitions. Quad-select submitted two quads and a
projection. The diagnostic exposes no physical controller pose or
vibration. These results establish event delivery. They cannot establish
controller aim, object hits or physical input latency.

## Direct GLES projection

For full-resolution single-layer browser sessions, add
`PACIFIC_DIRECT_GL=1` to the ordered build. A single projection can feed
the warp sampler directly if both images are single-slice and each view
covers the calibrated 90° square. A reversed vertical field of view
reverses the crop's vertical endpoints. Clamping to texel centers keeps
chromatic samples inside the requested rectangle, including packed
stereo. For straight alpha the sampler multiplies each linear color
sample by its alpha before output encoding. Premultiplied and opaque
colors already have the required RGB on the opaque black background.

This path avoids writing and resampling a 1280 × 1440 RGBA intermediate
for each eye. It retains the producer fence and reader protection.
Arrays, other fields of view and multiple layers still use the ordered
pass. Watch for `XR_DIRECT_GL` in a single-projection test and
`XR_ORDERED GL ready` if a subsequent frame needs general composition.

The official WebGPU input-selection benchmark used the GLES OpenXR
binding in ChromePublic 162. The direct path reported two 1280 × 1440
views, both vertically reversed, with premultiplied alpha. The original
page reported a 68.4 fps target and failed its initial two-shape test
in both runs.

| One Go run per build at 72 Hz | Stereo callbacks | Present records / distinct pairs | Elapsed s | Presents / fresh pairs per s | Warp sample to present, median / p95 ms |
|---|---:|---:|---:|---:|---:|
| Ordered | 445 | 768 / 381 | 15.503 | 49.48 / 24.51 | 45.89 / 101.44 |
| Direct | 442 | 738 / 365 | 15.058 | 48.94 / 24.17 | 45.05 / 100.73 |

Count only successful `XR_HISTORY row` records with positive present
timestamps in the benchmark session. Divide the number of intervals
(count minus one) by elapsed time from first to last such timestamp.
For fresh pairs, count distinct producer IDs. The ordered and direct
runs had 770 and 741 contiguous history rows respectively. Two and three
rows lacked successful presentation timestamps. These windows differ
slightly from the page's callback windows.

Direct sampling avoided the intermediate pass. It did not measurably
improve delivery in this comparison. The first presentation of a new
pair took 61.25 / 138.00 ms from publication in the ordered run and
57.74 / 121.46 ms in the direct run (median / p95). Repeated pairs
took longer from warp sample to buffer ready at p95, 38.86 ms rising
to 68.28 ms. One run per build cannot isolate the cause of this change.
The browser process lacked a live IMU connection. A warp sample here
is a software timestamp, so this test cannot measure motion to photon.

## Producer cadence experiment

Set `PACIFIC_GL_SCAN=1` together with `PACIFIC_DIRECT_GL=1`,
`PACIFIC_GRID=1`, `PACIFIC_GRID_ANCHOR=1`, `PACIFIC_GRID_LEAD_US=3500`
and `PACIFIC_APP_HZ=36` to test a GLES producer slot on each display
scan. Disable the split, drain and slack experiments. On the 72 Hz mode,
check for `XR_GL_SCAN period_ns=13903800` on the first wait. The GLES
application receives this period in `XrFrameState`. The warp worker
keeps its own schedule. If a frame is late the producer skips stale
slots instead of running a burst. Vulkan retains the two-scan producer
schedule and associated queue protections. Other panel modes keep their
existing pacing.

The same WebGPU benchmark confirmed the one-scan interval on the Go.
The page completed 473 stereo callbacks in 15.032 s and still failed
its 68.4 fps threshold. The [official test](https://github.com/immersive-web/webxr-samples/blob/6d548461574f733e2d0578deb32b6f0387735dab/webgpu/input-selection-benchmark.html#L127-L128)
uses a five-second warmup and a ten-second measurement. Our runtime
histories include warmup and use their own first and last timestamps.

The one-scan run had 623 contiguous history rows. Of these, 620 had
valid present times and 369 distinct pairs appeared in 14.710 s. The
fresh rate rose from 24.17 to 25.02 pairs/s while total presentations
fell from 48.94 to 42.08 per second. Warp sample to present was
44.99 / 128.34 ms (median / p95). The regression was visible before
latching. The p95 time from warp sample to ready buffer grew from
82.39 to 113.11 ms, while latch to present stayed within 12.42 to
12.43 ms at p95. Keep the one-scan option disabled for this workload.
Further testing should separate the app and warp GPU fence times with
the sample's MSAA and ripple effects toggled independently.

## Browser limits

The guest's [pose service](motiond.c) checks peer credentials against a
short package allowlist. ChromePublic is outside that list. The runtime
returned a stationary orientation with tracking off even while the
separate sensor service reported valid readings. This experiment leaves
the pose allowlist intact.

In separate media trials with the Bunny substitute, both WebGL and
WebGPU pages created an equirectangular media layer. The runtime
accepted one projection plus two equirect2 layers from each browser
session, switching from direct sampling to ordered composition. Each
page returned from 19 callbacks. Neither sample calls `getViewerPose`
in its frame loop, so the page-side stereo callback counter stayed
zero. These submissions do not establish decoded video quality or
frame pacing.
