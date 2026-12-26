# Dawn on the Go

Prism Dawn uses Google's native [Dawn Android release](https://github.com/google/dawn/releases/tag/v20261215.210404) at commit `8160642ae8abc4f428f909e7d8aecfda7bd05dcb`.
The demo runs WGSL through Tint and Dawn's OpenGL ES compatibility backend.
The separate test APK can also use the [private Pixel XL Vulkan driver](../../../vulkan/marlin/app/).
Both target Android 7.1, API 25, arm64-v8a. Locally compiled code targets Kryo.
The prebuilt Dawn archive retains the release's compiler settings.

## Build and run

Use the [Prism setup](../README.md) for the SDK, NDK, JDK, loader, runtime
and HyperXR headers. The demo also requires Python 3 and zip. The checks
add Node.js and npm. Downloads stay in the ignored build directory.
`fetch.py` checks release hashes before extraction. The test build uses a
locked esbuild install with package scripts disabled.

From the repository root, run

```sh
openxr/scene/dawn/build.sh demo
adb install -r openxr/scene/dawn/build/prism-dawn.apk
adb shell setprop debug.go.hz 60
adb shell setprop debug.go.eye 1024
adb shell 'setprop debug.go.eye_height ""'
adb shell setprop debug.go.ffr 384
adb shell setprop debug.go.center 10
adb shell am start -S -n org.gorevival.prism.dawn/android.app.NativeActivity
adb logcat -s GoDawn Prism Dawn PacificXR VrApi
```

Use the same [scene size, refresh rate and warm-up](../README.md) for
each comparison. The default 384×384 stereo pass uses the same fixed
density map, filtered checker and 1024×1024 resolve as the GLSL renderer.
Set `debug.go.ffr` to 0 for a fully shaded resolution test. Each
imported EGLImage uses the actual OpenXR swapchain dimensions. The common
OpenXR loop submits two projection views. Pacific XR then presents through
VrApi, which handles asynchronous timewarp. The application does no CPU
copy or readback during rendering.

## Dawn toggles for measurements

Two properties pass Dawn toggle names to the device, separated by commas.
They apply to the GLES demo, the checks and the
[Vulkan variant](../../prism14/dawn-vk/README.md), because all three create
their device in `start.h`. Each affects only the process that reads it.
The log lists every toggle in use as `Toggle <name>`.

```sh
adb shell setprop debug.go.dawn_on disable_robustness
adb shell setprop debug.go.dawn_off enable_integer_range_analysis_in_robustness
adb shell 'setprop debug.go.dawn_on ""; setprop debug.go.dawn_off ""'
```

`disable_robustness` removes the shader bounds checks and stops Dawn
enabling the driver's robust buffer access. Use it for measurement on
trusted content only. Compiled against the pinned headers on a host; not
yet run on a device.

## How stereo works

1. Dawn creates the EGL context. The demo passes that context to OpenXR.
   VrApi's TimeWarp thread needs a shared context with the same reset
   notification policy. The local EGL proc adapter requests the driver's
   default reset policy and retains robust buffer access.
2. The runtime supplies three GL textures per eye. Each becomes an EGLImage
   sibling imported into Dawn using `WrapExternalEGLImage`. This lets the
   resolve pass render into the actual swapchain storage.
3. WebGPU in this release lacks a multiview command. The app supplies a
   private GL proc table to its own Dawn device. It redirects the shared
   stereo vertex shader's generated `gl_InstanceID` input to `gl_ViewID_OVR`
   and attaches both two-layer intermediates with
   `glFramebufferTextureMultiviewOVR`. The scene and six-tap GI passes
   use these arrays. Both layers are explicitly initialized beforehand.
   The draw fails if translation is missing or the attachment query
   does not report a complete framebuffer with two views.
4. Each full-resolution resolve samples the corresponding array layer.
   Dawn validation stays enabled. No global EGL hooks, system driver changes
   or new public WebGPU features are installed.

This adapter is scoped to the pinned Tint code generation and this scene's
two intermediates. A Dawn upgrade needs fresh hardware verification.
Watch for `stereo vertex translated=1`, six EGLImage imports,
`numViews=2` and increasing `stereo=` frame counts.

## Running the tests

For a GLES-only build, leave `MARLIN_LIBS` unset. To test both backends
set it to the private Marlin arm64-v8a library directory. The resulting
`dawn-checks-private.apk` contains proprietary inputs. Keep it local.

```sh
openxr/scene/dawn/build.sh checks
adb install -r openxr/scene/dawn/build/dawn-checks.apk
adb shell am start -S -n org.gorevival.dawnproof/.Main --ez vulkan false
adb logcat -s GoDawn GoMarlin Dawn
```

When using the private build, install `dawn-checks-private.apk` in the
command above. Wait for `Dawn shutdown` before starting a second process
with `--ez vulkan true`. Confirm that the log includes the Marlin HAL and
the Qualcomm adapter. The isolated Vulkan library substitution is linked
only into the checks. The demo always uses GLES.

### Coverage

* `checks/select_tests.py` extracts 33 unchanged native end-to-end test
  bodies from Dawn's BasicTests, BufferTests and QueueTests at the pinned
  revision. A small native fixture maps their assertions to real buffer
  copies, validation scopes and mapped readback. It uses process-events
  callbacks and the direct native backend. This omits the wire, GoogleTest
  parameter matrix and capture/replay.
* Two project checks additionally run WGSL compute and render pipelines.
  They verify all 256 computed integers and all 2,048 RGBA pixels.
* QuickJS runs pinned [GPUWeb CTS](https://github.com/gpuweb/cts/tree/4bb3570b7ec5a0b76926627fd6ac1a07c437b718)
  TypeScript tests bundled into JS. The selected test functions, expected
  values and parameter builders come from the upstream sources. The harness
  replaces the browser GPU fixture with synchronous bindings to the local
  Dawn device. Every submitted buffer operation and validation scope goes
  through Dawn. Expected bytes are compared against mapped GPU data.
  The installer embeds the script and exposes no external script loading.

This is a targeted implementation check. Browser WebIDL and Promise
semantics, unrelated APIs, and the complete official test runner remain
outside its scope. A successful run does not establish WebGPU conformance.

### Go results

The Adreno 530 on Android 7.1 passed the following selection on the
system GLES 3.2 driver and the private Pixel XL Vulkan 1.1.87 driver.
Counts are per backend. The same tests ran on both.

| Selection | GLES | Pixel Vulkan |
| --- | ---: | ---: |
| Dawn native test bodies | 33/33 | 33/33 |
| Local WGSL compute and render readbacks | 2/2 | 2/2 |
| GPUWeb operation subcases, clear / copy / write | 416/416 | 416/416 |
| GPUWeb validation subcases, clear / copy | 188/188 | 188/188 |

The 604 executed subcases belong to 46 case parameter sets. The fixture
uses one default compatibility device per process. It skips the two
cross-device validation tests and fails explicitly on asynchronous cases.
To verify both runs, capture threadtime logcat from before the first launch
through the second shutdown. From the repository root run

```sh
python3 openxr/scene/dawn/checks/verify.py --pixel dawn.log
```

Omit `--pixel` for a GLES-only log. The verifier selects the last process
for each backend and rejects missing subcase groups and incomplete logs.

### Context creation with the Sailfish driver

On the Go running Android 14 system EGL, Adreno V@384.0 accepted
the adapter context but rejected Dawn's device with EGL_BAD_ATTRIBUTE.
A trace narrowed this to the EGL 1.5 robust-access attribute (0x31b2).
The fallback retries only when robustness was requested and the driver
advertises EGL_EXT_create_context_robustness. It substitutes 0x30bf with
the same true value. Check GL_CONTEXT_ROBUST_ACCESS_EXT on the resulting
context and stop if this guarantee is missing.

The ARM64 APK renderer then imported six EGLImages and reproduced its
1280×1440 per-eye reference frame. This is a private Dawn EGL resolver.
Other apps and the system driver are unchanged.
