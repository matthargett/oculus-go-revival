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
APKs. It checks SPIR-V multiview declarations and push constant offsets,
the density map's center, monotonicity and inverse, and APK library sets.

## Compare on the headset

Use one app at a time. Keep the Go awake and facing the same direction
during each measurement. Start a new process for each configuration.

```sh
pkg=org.gorevival.prism.gles
# For Pixel Vulkan use pkg=org.gorevival.prism
adb shell am force-stop "$pkg"
adb shell setprop debug.go.hz 60
adb shell setprop debug.go.ffr 1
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
* [resolve.glsl](resolve.glsl) gathers a single screen-space diffuse bounce
  using six samples on three axes. Estimate the horizon from opposing
  radial depth slopes to suppress flat surfaces. Use the nearer emitter's
  color and reduce ambient light in concavities. Sample the current eye
  only, accounting for the foveated coordinate derivative. The intermediate
  RGBA8 texture holds display-compressed color and 8-bit depth to 10 m.
  This approximates indirect light using visible surfaces. Missing
  off-screen emitters, edge bleed and subpixel shimmer are possible.
* The resolve draws one full-screen triangle per eye to two ordinary
  1024×1024 OpenXR swapchain images. The shared Vulkan path uses the
  runtime's EGL aliases for those final images. There is an intermediate
  GPU render and resample, with no application pixel readback. Projection
  and vertical conventions stay consistent between APIs. VrApi retains
  responsibility for lens distortion and asynchronous reprojection.

### Fixed foveation

This is shader-based, fixed-center foveation. It needs no hardware
fragment density map. For each axis of the intermediate image, map the
normalized coordinate `x` in [−1, 1] to ray coordinate
`y = x (a + (1 − a) |x|)`, with `a = inner / 1024`. The resolve applies
the analytic inverse to sample the intermediate image. At the center,
one scene texel spans one output pixel. Density gradually falls toward
the edges and corners. Foveation reduces scene shader work while the
resolve still runs at full resolution.

| `debug.go.ffr` | Scene per eye | Scene fragments relative to full | Linear density at the edge |
| --- | --- | --- | --- |
| `1`, `320` or unset | 320×320 | 9.8% | 18.5% |
| `352` | 352×352 | 11.8% | 20.8% |
| `384` | 384×384 | 14.1% | 23.1% |
| `416` | 416×416 | 16.5% | 25.5% |
| `448` | 448×448 | 19.1% | 28.0% |
| `512` | 512×512 | 25.0% | 33.3% |
| `640` | 640×640 | 39.1% | 45.5% |
| `768` | 768×768 | 56.3% | 60.0% |
| `0` | 1024×1024 | 100% | 100% |

The default prioritizes frame pacing at 72 Hz. At 320, the center
still has one input texel per output pixel along each axis. Textures
near the periphery and straight edges lose visible detail. Try 384 or
448 at 60 Hz for higher quality and check the compositor stale count.

The test exercises application-side multiview. The current Pacific XR
binding still presents two single-layer color swapchains. No runtime
array-swapchain or foveation extension is required or advertised by
this test.
