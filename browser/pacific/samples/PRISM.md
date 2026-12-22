# Prism in WebXR with WebGPU

Prism uses the scene from [the native Dawn version](../../../openxr/scene/dawn/README.md).
It runs standalone on the temporary WebSamples loopback origin. The browser
uses its own WebGPU implementation and the usual Android XR binding.
No polyfill or driver is provided by this page. CDP substitutes a complete
private page after verifying the pinned WebGPU barebones document. It
records hashes for the source WGSL and the served script. Treat this as
an application diagnostic outside the official sample matrix.

## Running the experiment

Follow [the RAM automation setup](AUTOMATION.md). Launch Chrome with
the OpenXR and WebXR WebGPU features, the Monado service and the
72 Hz profile. Use the same IPC settings for the native comparison.
Run each invocation separately while the temporary guest has time.

```sh
export PACIFIC_XR_SETTLE=1
PACIFIC_PRISM=1280 PACIFIC_PRISM_CHECK=1 node cdp.mjs webgpu/vr-barebones.html
PACIFIC_PRISM=1280 node cdp.mjs webgpu/vr-barebones.html
PACIFIC_PRISM=768 node cdp.mjs webgpu/vr-barebones.html
```

PACIFIC_PRISM is shading width per eye. Both final 1280 × 1440 slices
must be present. Width 1280 shades every pixel. Width 768 uses a
768 × 864 foveated intermediate for the scene and bounce. Set
PACIFIC_PRISM_LINEAR=1 to disable the density mapping at a reduced
width. PACIFIC_CENTER selects the percentage occupied by the center
at full density, with a default of 10 and the same cap as quality.h.

Each pair shares one pose query, animation clock and queue submission.
The first pass shades two reflective cubes, two glazed pyramids and
three orbiting spheres with two lights, shadows and volumetric scattering.
The second pass samples six horizons for the indirect bounce. The third
resolves each eye to its actual XR subimage. The projection matrix yields
the per-eye FOV including asymmetry. Top-row-first texture coordinates
require top and bottom tangents in that order. The single WGSL source
change mirrors the bounce offsets vertically as in Vulkan bounce.glsl.
The projection color texture uses the XR binding's preferred format.
Chromium requests [sRGB output](https://chromium.googlesource.com/chromium/src/+/b8b3d567f935b5119cf60ac377e3b9cfcc8bc657/device/vr/openxr/android/openxr_graphics_binding_open_gles.cc#39)
and disables automatic sRGB encoding when copying the page's display codes.

WebGPU issues six draws, one per eye for each pass. It uses the existing
uniform-selected vertex entry point to avoid dependencies on
firstInstance. Vulkan can use one multiview draw in each of the first
two passes. Compare end-to-end runtime performance with these differences
in mind. This case does not exercise native WebGPU multiview.

## Evidence

The readback run copies the real XR color layer on row 820 at frames 7
and 20 and row 720 at frame 14. The verdict requires detail, distinction
between eyes, and a changing hash in each eye. Three rows do not check
the full view. Keep captures separate from timed runs.

Timing mode waits five seconds before measuring ten seconds of XR
callbacks. The result includes both callback timestamps (fps) and elapsed
wall time between queue submissions (submitFps). At most two submissions
can be outstanding. Queue time includes notification latency. CPU callback
time ends after submit. The final wait drains pending work before exit.
Compare to the native application's xrEndFrame rate, and check fresh
presentation separately using Monado and SurfaceFlinger logs. A successful
structural check does not imply a frame rate target was met.

Run host tests with `node --test cdp.test.mjs prism.test.mjs`. Set
PRISM_HOST_PAGE to the unmodified webgpu/vr-barebones.html file from
the pinned sample archive to test positive replacement as well.
