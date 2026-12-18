# Prism

Prism is a small ARM64 OpenXR load test for an Oculus Go on Android
7.1.1. Face forward to see two metallic cubes, two glazed triangular
pyramids and three orbiting spheres above a checkerboard floor. Turn
your head to see the pavilion. All three builds use the same animation clock,
geometry, lighting, field of view and stereo density map.

The GLES build uses the Go's system GL driver. The Vulkan build uses a
private Pixel XL driver in the application process. [Prism Dawn](dawn/)
uses native WebGPU over GLES. All three use the
[API 25 loader](../loader/), Android runtime broker and
[Pacific XR](../runtime/VULKAN.md) to present through VrApi.
Keep the private libraries and binaries on your development machine and
headset. There is no system graphics driver replacement.

## Build locally

Follow the [runtime setup](../runtime/README.md) to build and install the
broker and runtime and build the API 25 loader. Use the same NDK, SDK,
JDK and HyperXR environment. For Vulkan, first prepare the
[private client libraries](../../vulkan/marlin/app/).
The build uses Python 3, NDK Clang, `glslc` and `spirv-val`. Both renderers
use the same generated shader header. By default the shader tools come
from the current NDK. On an Intel Mac with NDK r30 we used the r27d
shader binaries as described in the [Marlin notes](../../vulkan/marlin/).

From the repository root, with the toolchain environment set, run

```sh
# Optional override for hosts where the current NDK shader tools crash
export SHADER_TOOLS=/path/to/ndk-r27d/shader-tools/darwin-x86_64
export MARLIN_LIBS=/path/to/private/arm64-v8a
openxr/scene/build.sh
python3 openxr/scene/test.py
adb install -r openxr/scene/build/prism-gles.apk
adb install -r openxr/scene/build/prism-pixel.apk
```

Use `openxr/scene/build.sh gles` to build only GLES without the private
libraries. Use `pixel` to build Vulkan only. The offline test expects both
APKs and a host C++17 compiler (`CXX` or `c++`). It checks the actual
extent parser, SPIR-V multiview declarations and push constant offsets,
eye-local map and inverse, checker coverage and APK library sets.

## Compare on the headset

Use one app at a time. Keep the Go awake and facing the same direction
during each measurement. Start a new process for each configuration.

```sh
pkg=org.gorevival.prism.gles
# For Pixel Vulkan use pkg=org.gorevival.prism
adb shell am force-stop "$pkg"
adb shell setprop debug.go.hz 60
adb shell setprop debug.go.eye 1024
adb shell 'setprop debug.go.eye_height ""'
adb shell setprop debug.go.ffr 384
adb shell setprop debug.go.center 10
adb shell am start -W -n "$pkg/android.app.NativeActivity"
adb logcat -s Prism:I PacificXR:I GoPace:I VrApi:I
```

Repeat at 72 Hz and with the other package. Wait through warmup. Check
`Prism` for eye offsets, multiview selection and frame count and check
`GoPace` for the actual refresh request, intervals and stale-frame counts.
Use the same FFR setting, duration and thermal conditions for both APIs.
Submission timing and VrApi status cannot establish display scanout or
prove a specific amount of asynchronous timewarp. Do a visual check for
stereo depth, stable scale, consistent orientation and correct tracking.

Back, Escape and a gamepad Mode key release request a clean exit when
delivered to the Android activity. Some Android installations intercept
the PS button before the application receives it. Switching away lets the
runtime leave VR. Returning should re-enter VR. Check for a matching
process ID to distinguish resume from a new launch.

Restore any original debug values. If initially unset, clear them with

```sh
adb shell 'setprop debug.go.eye ""'
adb shell 'setprop debug.go.eye_height ""'
adb shell 'setprop debug.go.center ""'
adb shell 'setprop debug.go.ffr ""'
adb shell 'setprop debug.go.hz ""'
```

## Render path

* [prism.cpp](prism.cpp) locates both eyes at OpenXR's predicted display
  time. The scene pass gets independent position, quaternion and tangent
  bounds per eye. Both eyes share a time and an animation transform.
* [vulkan.cpp](vulkan.cpp) enables core Vulkan 1.1 multiview. One draw
  fills a two-layer RGBA8 texture with view mask 3 and `gl_ViewIndex`.
  Full-screen coverage allows `loadOp=DONT_CARE` on this driver.
  [gles.cpp](gles.cpp) issues the equivalent draw with
  `GL_OVR_multiview2` and `gl_ViewID_OVR`.
* [scene.glsl](scene.glsl) and [prism.wgsl](dawn/prism.wgsl) trace the
  same scene. Amber and blue directional lights cast two moving shadows
  from each object. Box silhouettes use projected support planes. Pyramid
  shadows use ray clipping. The transition widens as the gap between the
  caster and receiver grows. Metallic faces trace one reflected ray into
  the pavilion, tile or a pyramid. The two lights evaluate visibility
  again at the reflected receiver so moving shadows appear in the mirror.
* For fog, intersect each eye ray with the four solids' extruded shadow
  volumes and integrate the illuminated distance to the visible surface
  or 5.5 m. Rounded caster proxies, overlapping chord lengths and a single
  scattering term keep this fast. Spheres cast surface shadows only.
  Reflected rays reuse direct lighting and skip a second fog integral.
* [bounce.glsl](bounce.glsl) gathers a single screen-space diffuse bounce
  using six samples on three axes. Estimate the horizon from opposing
  radial depth slopes to suppress flat surfaces. Use the nearer emitter's
  color and reduce ambient light in concavities. Sample the current eye
  only, accounting for the foveated coordinate derivative. The intermediate
  RGBA8 texture holds display-compressed color and 8-bit depth to 10 m.
  This approximates indirect light using visible surfaces. Missing
  off-screen emitters, edge bleed and subpixel shimmer are possible.
  This second multiview pass runs at the shaded scene extent. Keeping
  the six taps here avoids multiplying their cost by the final eye area.
  Both intermediate arrays use bilinear filtering and clamp at the edges.
* [resolve.glsl](resolve.glsl) draws one full-screen triangle per eye to two
  OpenXR swapchain images (1024×1024 by default). The shader performs
  one bilinear lookup per output pixel. The shared Vulkan path uses the
  runtime's EGL aliases for those final images. There is an intermediate
  GPU render and resample, with no application pixel readback. Projection
  and vertical conventions stay consistent between APIs. VrApi retains
  responsibility for lens distortion and asynchronous reprojection.

### Per-eye resolution

The three apps read these debug properties at process startup. Change
one setting at a time and use `am start -S` to force a fresh process.

| Setting | Default | Meaning |
| --- | --- | --- |
| `debug.go.eye` | 1024 | Width submitted to OpenXR, from 320 to 2560 in steps of 16 |
| `debug.go.eye_height` | same as width | Height submitted to OpenXR, same valid range |
| `debug.go.ffr` | 384 | Scene width, capped by the output width when unset. Set 0 to shade every output pixel, 1 for 320, or use a multiple of 16 from 320 through the eye width. Height scales proportionally. |
| `debug.go.center` | 10 | Requested full-density span, in percent of each output axis, from 0 to 80. Ignored when the scene and eye extents match. |

The startup `Prism` line `eye=WxH source=WxH center=F` reports the
submitted extent, shaded extent and effective horizontal full-density
fraction. Invalid requests stop startup. Check for stereo submission and
the corresponding runtime texture sizes. Old shared Vulkan runtimes
accept only 1024×1024. Higher sizes need a runtime and device supporting
those exact swapchains. The input range alone says nothing about
allocation success, throughput or compositor behavior.

To test genuine supersampling, set `debug.go.ffr` to 0 and vary
`debug.go.eye`. Keep `debug.go.eye_height` empty for square images.
1440² exceeds the runtime's usual 1024² eye texture and covers both
dimensions of the raw 1280×1440 half-panel. Set 1280 and 1440 explicitly
for the latter. Pixel counts alone do not account for lens distortion.
The application preserves the OpenXR FoV at all sizes. VrApi resamples
the submitted eye images during distortion and timewarp. A 320×320
scene reconstructed at 1440×1440 is an upscale.

### Fixed foveation and checker filtering

The scene and inverse passes derive the forward-ray center separately
from each eye's tangent bounds, before applying the predicted head
rotation. For Vulkan the inverse pass also accounts for the flipped
vertical axis. On each half-axis, let `x` be the positive distance from
that center normalized to the edge, `a` the source-to-output ratio and
`r` the full-density radius in source coordinates. The ray distance is

```
a*x + (1-a) * (max(x-r, 0)/(1-r))²
```

The central region is linear at one source texel per output pixel.
A quadratic shoulder matches both its position and derivative. The
resolve uses the analytic inverse. The GI pass uses the reciprocal
of the forward derivative to space its taps.
The full-density region uses up to half the source samples along each
axis, leaving the rest for the periphery. At 384 → 1024 the default
span is about 102 pixels wide. Increasing the scene width raises
peripheral detail. The outermost linear density is
`a / (a + 2*(1-a)/(1-r))`. At the default it is about 18%. A 320 → 1440
reconstruction with a requested 16% center has only 6.7% at the edge.
The wider output can therefore amplify stair-steps on distant geometry.
Setting center to 0 restores the old quadratic falloff around the
eye's forward ray. Full shading bypasses the warp entirely.

The checker used to test one point per source pixel. At a grazing angle
one pixel can cover many alternating tiles. Both shaders now take the
projected footprint after floor and mirror rays reconverge. They integrate
the alternating rows analytically and filter the grout lines. This keeps
small head rotations from toggling unresolved tiles at full contrast.
No motion history or cross-eye blending is used. Look up and down with
the floor crossing the middle of each lens and compare with full shading.

The test exercises application-side multiview. The current Pacific XR
binding still presents two single-layer color swapchains. No runtime
array-swapchain or foveation extension is required or advertised by
this test.
