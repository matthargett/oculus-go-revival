# Test ANGLE multiview on the Go

This is an opt-in experiment against ANGLE
`b8bf89707a24473f414051bf05af884ea788d2dc`, pinned by Chromium
`b8b3d567f935b5119cf60ac377e3b9cfcc8bc657`. The patch has been applied to
the pinned sources and its capability expression has a host test. A full
arm64 build of this ANGLE patch has not been tested. The old profile
also hit an earlier ES version check in run 254. The newer
[driver experiment](#test-the-unmodified-browser) exercises the installed
browser with native hardware state and requires no ANGLE source changes.

## Can the installed APK load a substitute?

Run `python3 inspect-apk.py /path/to/ChromePublic.apk` to inspect the
pinned Android 162 arm64 package. The tool checks the full APK SHA-256
before parsing the mapped ELF. The APK has no separate ANGLE graphics
libraries. Its 257,559,112-byte AArch64 libchrome.so imports libEGL.so and
eglGetProcAddress. It has no direct dependency on libGLESv2.so.
Presence of a switch string in the binary alone proves little about its use.

[Chromium's Android GL loader][loader] selects embedded ANGLE by default.
`--use-dynamic-angle` selects the Android loader names libGLESv2.so and
libEGL.so. It does not take a path to a custom ANGLE build. The
[Android 14 EGL wrapper][framework] filters advertised extensions and
omits EGL_ANGLE_create_context_webgl_compatibility and
EGL_ANGLE_create_context_client_arrays. [Chromium][context] needs those
attributes to meet its [passthrough decoder checks][checks]. A
package-specific ANGLE developer APK is useful to validate native GLES
first. Expect to rebuild Chromium for WebGL. Do not replace system libraries
or relax browser validation.

## What blocks native draws?

The [guest inventory][inventory] has Qualcomm GLES GL_OVR_multiview2 and
Vulkan 1.1.87 multiview with up to six views. Chrome's [WebGL command
decoder][decoder] requires passthrough. Compare both [Android routes][routes]
in separate cold browser launches with all other XR options identical.

```text
--use-gl=angle --use-angle=gles --use-cmd-decoder=passthrough
--use-gl=angle --use-angle=vulkan --use-cmd-decoder=passthrough
```

1. [ANGLE GLES][gles] relies on viewport-layer shader extensions missing
   from this driver. A native Qualcomm GL extension is insufficient.
2. [ANGLE Vulkan][minimum] first requires VK_KHR_image_format_list, absent
   on the original guest. Verify this requirement separately. This patch
   supplies no Vulkan features.
3. ANGLE [gates OVR_multiview2][gate] on both multiview and Bresenham
   rasterization. The unmodified Pixel HAL lacks VK_EXT_line_rasterization. Forcing
   `bresenhamLineRasterization` would [request unsupported device
   functionality][lines]. ANGLE [disabled shader line emulation on
   Android][disabled] and later [removed the emulation][removed]. This
   leaves a testable question about the old multiview restriction.
4. The local experiment leaves Vulkan device creation unchanged. It tries
   the default single-view line rasterizer for multiview only on Android
   vendor 0x5143, device 0x05030004, driver 0x80180000, with a format list,
   native multiview and two or more views. The GN flag defaults off.
   This tests the GLES extension exposed to WebGL. The [WebGPU API in this browser][dawn] lacks
   the sample's view-instancing features.

## Why the Vulkan backend fell back in RAM run 254

This run used **stock ChromePublic 162**, the experimental format-list
HAL and the Vulkan launch flags above. The caps APK counted 34 device
extensions including VK_KHR_image_format_list, with no
VK_EXT_provoking_vertex. Three GPU processes reached ANGLE 2.1.29934
`b8bf89707a24` on Vulkan 1.1.87. All three failed the ES 3.0 context
request with EGL_BAD_ATTRIBUTE and exited. The final probe identified
ANGLE on **OpenGL ES 3.2**, with no WebGL multiview extensions.

* ANGLE [tests provokingVertexLast][feature] to select flat shading from
  the last vertex as GLES requires. Without that support its [Vulkan
  renderer][maxes] caps the exposed version at ES 2.0, even when the
  minimum format-list requirement passes. This alone suffices to reject
  ES 3.0. Other limits could remain once it is fixed.
* [DisplayVk][display] forwards this ceiling. The [final context
  check][badattr] emits the exact observed error, “Requested version is
  not supported”, even if early EGL validation is disabled.
* Chromium's [graphics information collector][collector] explicitly
  disables fallback to a lower ES version. [Context creation][fallback]
  therefore returns an error. The later GLES 3.2 result is a different
  ANGLE backend. No Vulkan-backed WebGL context was demonstrated.

The first four immersive requests were rejected. Retrying projection
and input selection without space warp yielded 35/35 and 33/33 stereo
callbacks with distinct 1280×1440 eye rows via packed draws. The WebGPU
retry observed 32 stereo callbacks, but the device was lost before
readback. No native draws passed. The separate shared-image access
errors need their own AHB import tests. The ES context error alone
does not explain those failures.

**The original HAL cannot satisfy a forced ES version.**
Forcing [provokingVertex][request] would request an unavailable device
extension. A version override would conceal incorrect flat interpolation.
The driver experiment below tests indexed and non-indexed flat
colors, changes of mode within one render pass and primitive restart.
Transform feedback remains unavailable in the Vulkan HAL. The native GLES path is an independent
option, but would require ANGLE to forward OVR framebuffer attachments
and native view IDs without also multiplying instance counts.

## Reproduce

Run `python3 test-gate.py` with a C++17 compiler. It compiles the exact
edited expression with mock capabilities and checks all 256 combinations
in each build mode. This test cannot validate GN wiring or GPU rendering.

Use Linux x86-64, depot_tools and an Android-enabled checkout per
[ANGLE's Android instructions][setup]. The [ANGLE CI dashboard][ci]
is useful for build arguments. An unmodified upstream CI binary does
not contain this experiment. Set LAB to this directory before changing
directories. In the pinned ANGLE source root, after syncing Android
dependencies, first check the revision and patch.

```sh
test "$(git rev-parse HEAD)" = b8bf89707a24473f414051bf05af884ea788d2dc || exit 1
git apply --check "$LAB/native.patch" && git apply "$LAB/native.patch" || exit 1
gn gen out/Pacific --args='target_os="android" target_cpu="arm64" arm_control_flow_integrity="none" is_debug=false is_component_build=false angle_enable_vulkan=true angle_pacific_multiview_test=true'
autoninja -C out/Pacific angle_chromium_apk
```

The [standalone target][apk] produces `out/Pacific/apks/AngleLibraries.apk`.
Use Android's per-package selection for one debuggable, Java-launched GLES
test in a disposable guest. Confirm the actual renderer. Run the
MultiviewRenderPrimitiveTest line, strip and loop cases and dEQP line
coverage before testing repeated eye-specific clears and draws.

For the browser, follow the [Chromium Android build instructions][chrome]
at the revision above. Apply the same patch inside `third_party/angle`
after verifying its revision. Set the arm64 Android build's
`angle_enable_vulkan=true` and `angle_pacific_multiview_test=true`.
Build `chrome_public_apk`. Chromium documents at least 100 GB free, beyond
the [standard hosted Linux runner's 14 GB][runners]. Use a suitably sized
Linux builder. No remote build or installation is automated here.

Start with the [probe and XR scene checks](../samples/MULTIVIEW.md).
Require a Vulkan renderer, actual OVR support, a successful independent
red and green array-slice test, then real XR multiview attachments,
native draws, separate eye detail and disparity across repeated frames.
Check the browser log for GPU restarts and fallback. Compare against the
same build with the GN flag off. Keep the packed path available until
these checks and primitive tests pass.

[loader]: https://github.com/chromium/chromium/blob/b8b3d567f935b5119cf60ac377e3b9cfcc8bc657/ui/gl/init/gl_initializer_android.cc#L26-L78
[framework]: https://android.googlesource.com/platform/frameworks/native/+/android-14.0.0_r1/opengl/libs/EGL/egl_platform_entries.cpp#98
[context]: https://github.com/chromium/chromium/blob/b8b3d567f935b5119cf60ac377e3b9cfcc8bc657/ui/gl/gl_context_egl.cc#L226-L298
[checks]: https://github.com/chromium/chromium/blob/b8b3d567f935b5119cf60ac377e3b9cfcc8bc657/gpu/command_buffer/service/gles2_cmd_decoder_passthrough.cc#L1404-L1418
[inventory]: ../../../platform/pacific/graphics/results/go-android14.json
[routes]: https://github.com/chromium/chromium/blob/b8b3d567f935b5119cf60ac377e3b9cfcc8bc657/ui/gl/init/gl_factory_android.cc#L76-L87
[decoder]: https://github.com/chromium/chromium/blob/b8b3d567f935b5119cf60ac377e3b9cfcc8bc657/gpu/command_buffer/service/feature_info.cc#L1546-L1553
[gles]: https://github.com/google/angle/blob/b8bf89707a24473f414051bf05af884ea788d2dc/src/libANGLE/renderer/gl/renderergl_utils.cpp#L2743-L2745
[minimum]: https://github.com/google/angle/blob/b8bf89707a24473f414051bf05af884ea788d2dc/src/libANGLE/renderer/vulkan/vk_renderer.cpp#L5575-L5584
[gate]: https://github.com/google/angle/blob/b8bf89707a24473f414051bf05af884ea788d2dc/src/libANGLE/renderer/vulkan/vk_caps_utils.cpp#L1314-L1320
[lines]: https://github.com/google/angle/blob/b8bf89707a24473f414051bf05af884ea788d2dc/src/libANGLE/renderer/vulkan/vk_renderer.cpp#L4611-L4617
[disabled]: https://github.com/google/angle/commit/84a32193d47717f2bfaf098d417f69516681ce01
[removed]: https://github.com/google/angle/commit/3b988fef3002eb532ed39c862eda55f5779d1fd8
[dawn]: https://github.com/google/dawn/blob/08ce7086e35ffafb3058289d36752e6a2882fb54/src/dawn/dawn.json
[setup]: https://github.com/google/angle/blob/b8bf89707a24473f414051bf05af884ea788d2dc/doc/DevSetupAndroid.md
[ci]: https://ci.chromium.org/p/angle/g/ci/console
[apk]: https://github.com/google/angle/blob/b8bf89707a24473f414051bf05af884ea788d2dc/BUILD.gn#L1878-L1883
[chrome]: https://chromium.googlesource.com/chromium/src/+/main/docs/android_build_instructions.md
[runners]: https://docs.github.com/en/actions/reference/runners/github-hosted-runners
[feature]: https://github.com/google/angle/blob/b8bf89707a24473f414051bf05af884ea788d2dc/src/libANGLE/renderer/vulkan/vk_renderer.cpp#L5900-L5901
[maxes]: https://github.com/google/angle/blob/b8bf89707a24473f414051bf05af884ea788d2dc/src/libANGLE/renderer/vulkan/vk_renderer.cpp#L5519-L5523
[display]: https://github.com/google/angle/blob/b8bf89707a24473f414051bf05af884ea788d2dc/src/libANGLE/renderer/vulkan/DisplayVk.cpp#L431-L434
[badattr]: https://github.com/google/angle/blob/b8bf89707a24473f414051bf05af884ea788d2dc/src/libANGLE/Context.cpp#L792-L800
[collector]: https://github.com/chromium/chromium/blob/b8b3d567f935b5119cf60ac377e3b9cfcc8bc657/gpu/config/gpu_info_collector.cc#L99-L108
[fallback]: https://github.com/chromium/chromium/blob/b8b3d567f935b5119cf60ac377e3b9cfcc8bc657/ui/gl/gl_context_egl.cc#L359-L369
[request]: https://github.com/google/angle/blob/b8bf89707a24473f414051bf05af884ea788d2dc/src/libANGLE/renderer/vulkan/vk_renderer.cpp#L4160-L4164

## What the A5xx can do

The Pixel HAL and newer Qualcomm HAL use the same A5xx register.
Mesa's [A5xx register definitions](https://chromium.googlesource.com/external/gitlab.freedesktop.org/mesa/mesa/+/d9799d64d3deaca8a9898014773746e3aef5e0d4/src/freedreno/registers/adreno/a5xx.xml#2367)
place PROVOKING_VTX_LAST in bit 10 of PC_PRIMITIVE_CNTL at 0xe384.
Freedreno [sets it](https://chromium.googlesource.com/external/gitlab.freedesktop.org/mesa/mesa/+/d9799d64d3deaca8a9898014773746e3aef5e0d4/src/gallium/drivers/freedreno/a5xx/fd5_rasterizer.c#70)
and [emits the register](https://chromium.googlesource.com/external/gitlab.freedesktop.org/mesa/mesa/+/d9799d64d3deaca8a9898014773746e3aef5e0d4/src/gallium/drivers/freedreno/a5xx/fd5_emit.c#704)
with stride and primitive restart. The control is part of rasterization state.

Static inspection found the same type-4 packet header 0x40e38401 in
both Qualcomm Vulkan libraries. Offsets below are ELF virtual addresses.
Use the arm64 disassembler and follow the adjacent 32-bit payload
through the paired store. A search for a contiguous literal misses it.

| HAL build ID | Header construction | Payload load | Paired store |
| --- | --- | --- | --- |
| 6d49c7cf2544f53b9dba66b054c11668 | 10a230 + 10a238 | 10a278 from x30+570 | 10a27c |
| Same build, second site | 10acf0 + 10acf4 | 10ad0c from x19+a64 | 10ad10 |
| 5b6f1c4e8e9b906b1fa6970431f3736b | e9ef8 + e9efc | e9ef4 from x20+578 | e9f00 |

Neither contains the extension name. The offsets differ even where
the intended packet is the same. A global bit change would break
first-vertex pipelines. The Pixel-specific adapter preserves primitive
restart and stride, checks both streams of each newly created pipeline
and keeps shared shader data untouched. It does not change the newer HAL.

## Test the unmodified browser

Use the private Android 14 RAM guest with
[per-pipeline provoking vertex support](../../../platform/pacific/graphics/format-lists/PROVOKING.md)
and the separate [Bresenham option](../../../platform/pacific/graphics/format-lists/BRESENHAM.md).
The first addresses the ES version check. The second addresses the
ANGLE Vulkan line requirement. Neither implements WebGPU view
instancing. Keep the original native GLES and packed stereo controls.

The two guest profiles passed the provoking vertex readbacks and all
20 applicable CTS cases in runs 262 and 263. Run 264 then rendered
rectangular and Bresenham lines with the precise expected differences.
Both default and LAST colors remained correct when alternating
pipelines. No browser flags were used to override the device features.

In RAM run 265 ChromePublic 162 initialized ANGLE 2.1.29934 on Vulkan
1.1.87 without the old ES 3.0 context error. Three GPU processes then
failed Graphite's adapter validation. The subsequent probe identified
the GLES renderer and reported no WebGL multiview or WebGPU view
instancing features. A Vulkan initialization line by itself is
insufficient evidence of a Vulkan-backed WebGL context.

The Android [Graphite callback][callback] obtains the Vulkan adapter
name, vendor ID and driver version. The [common check][shared] passes
them to the [Android compatibility policy][android]. Its Qualcomm
branch qualifies only Adreno 630 with driver newer than 512.444.0.
This Go reported Adreno 530 and 512.384.0. A separate [automatic ANGLE
selection check][auto] also excludes older Qualcomm drivers due to
multi-plane texture copy problems. This distinction matters when
testing an explicit renderer in an isolated guest.

In RAM run 266 a temporary command line selected ANGLE Vulkan and the
passthrough decoder with `--use-gl=angle --use-angle=vulkan
--use-cmd-decoder=passthrough`. The second test also appended
`SkipVulkanBlocklist` to the existing `--enable-features` list for
this process, using Chromium's [diagnostic feature][trial].
The [two-layer test](../samples/multiview-probe.js) identified ANGLE on
Adreno 530 Vulkan 1.1.87. It reported OVR_multiview2 with four views.
One draw produced RGBA8 (255, 0, 0, 255) and (0, 255, 0, 255) in the
two layers. WebGL returned no error. The guest logged the line and LAST
state changes on both pipeline streams. The WebGPU adapter still
reported neither of the sample's view-instancing features.

The original projection sample recognized OVR_multiview2 but its
button remained disabled because it checked only OCULUS_multiview.
Report the renderer probe separately from immersive presentation and
label the [gate correction](../samples/fixes.json) when used.
Keep the compatibility trial out of the ordinary browser command line.
One passing draw cannot qualify this GPU for general Graphite use.

[trial]: https://chromium.googlesource.com/chromium/src/+/b8b3d567f935b5119cf60ac377e3b9cfcc8bc657/ui/gl/gl_switches.cc#763
[callback]: https://chromium.googlesource.com/chromium/src/+/b8b3d567f935b5119cf60ac377e3b9cfcc8bc657/gpu/ipc/service/gpu_init_2.cc#1169
[shared]: https://chromium.googlesource.com/chromium/src/+/b8b3d567f935b5119cf60ac377e3b9cfcc8bc657/gpu/vulkan/vulkan_util.cc#198
[android]: https://chromium.googlesource.com/chromium/src/+/b8b3d567f935b5119cf60ac377e3b9cfcc8bc657/ui/gl/gl_switches.cc#832
[auto]: https://chromium.googlesource.com/chromium/src/+/b8b3d567f935b5119cf60ac377e3b9cfcc8bc657/ui/gl/gl_switches.cc#607

### Why the WebGL probe passed but immersive entry failed in run 267

ChromePublic 162 repeated the two-layer Vulkan draw. The gate-corrected
projection page reported `OVR_multiview2` and then `NotSupportedError`
on immersive entry. Four attempts in the guest log hit the same
`gl_factory.cc:110` error. The requested pair was
`(gl=egl-angle,angle=vulkan)` and the only allowed pair was
`(gl=egl-gles2,angle=none)`.

Chromium's [Android OpenXR binding][xr-init] explicitly calls
`gl::DisableANGLE()` before `InitializeGLOneOff()` and checks that its
own EGL context is native. With ANGLE disabled the [decoder check][xr-dec]
returns false before reading `--use-cmd-decoder`. The [Android GL factory][xr-gl]
therefore lists only EGL/GLES2. The [implementation selector][xr-selector]
treats `--use-angle=vulkan` alone as an implicit `--use-gl=angle`, so
removing just one of these switches still forces a conflicting choice.

To test a Vulkan WebGL renderer alongside native EGL in the XR process,
omit **both** switches. Keep `--use-cmd-decoder=passthrough` and append
`DefaultANGLEVulkan,SkipVulkanBlocklist` to the guest's existing
`--enable-features` list for this isolated experiment. The [feature
check][xr-default] respects a local ANGLE Vulkan disable. The [display
initializer][xr-order] puts Vulkan first where ANGLE supports it and a
backend has not been forced. Verify the actual renderer, immersive
session and both eye readbacks separately. A default can fall back.

[xr-init]: https://chromium.googlesource.com/chromium/src/+/b8b3d567f935b5119cf60ac377e3b9cfcc8bc657/device/vr/openxr/android/openxr_graphics_binding_open_gles.cc#97
[xr-dec]: https://chromium.googlesource.com/chromium/src/+/b8b3d567f935b5119cf60ac377e3b9cfcc8bc657/ui/gl/gl_utils.cc#108
[xr-gl]: https://chromium.googlesource.com/chromium/src/+/b8b3d567f935b5119cf60ac377e3b9cfcc8bc657/ui/gl/init/gl_factory_android.cc#76
[xr-selector]: https://chromium.googlesource.com/chromium/src/+/b8b3d567f935b5119cf60ac377e3b9cfcc8bc657/ui/gl/init/gl_factory.cc#37
[xr-default]: https://chromium.googlesource.com/chromium/src/+/b8b3d567f935b5119cf60ac377e3b9cfcc8bc657/ui/gl/gl_switches.cc#679
[xr-order]: https://chromium.googlesource.com/chromium/src/+/b8b3d567f935b5119cf60ac377e3b9cfcc8bc657/ui/gl/init/gl_display_initializer.cc#101

### Native multiview in an immersive session

Run 268 used the combined feature selection above, the optional line
adapter and cube profile. The Vulkan probe still returned exact red and
green. With only the entry gate changed in the projection sample,
ChromePublic entered immersive VR and completed 31 stereo callbacks with
62 native multiview draws. In the actual 1280 × 1440 XR array, the
sampled rows on frames 7, 14 and 20 differed in 913, 769 and 914 pixels
between eyes. Both eyes had detail and all three GL reads succeeded.

Use `launch.sh --angle-xr` in the disposable lab to request these
renderer features and WebXR layers. Run the [readback control](../samples/AUTOMATION.md#read-both-eyes-after-the-projection-gate-correction).
The launch option opts into a Chromium Vulkan blocklist exception for
this guest only. Leave it off outside this test. This covers a WebGL
projection layer and sampled rows, with no claim about the full field,
general Graphite stability or native WebGPU view instancing.
