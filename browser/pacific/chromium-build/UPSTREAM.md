# Upstream changes to watch

**Read on 25 December 2026. Nothing here is in the series.** The three
changes that matter most are unmerged and do not apply to the pin. This
file exists so the next pin bump starts from a list.

Pin: Chromium r1779132 (162.0.8232.0), Dawn 08ce7086, ANGLE b8bf8970.
"Applies" means the patch text applied to sparse checkouts of the pin
with this series applied first. Nothing was compiled.

## Already in the pin

| Change | What it does |
| --- | --- |
| chromium 8709735 | Avoid storing cleared WebGPU swapchain textures at frame end |
| chromium 8710073 | Use the requested texture size for OpenXR projection layers |
| chromium 8780021, dawn 357697 | Dawn roll carrying a Vulkan layout-transition fix |

## Worth carrying once they can be rebased

| Order | Change | State | Applies | Why |
| --- | --- | --- | --- | --- |
| 1 | dawn 357698 | open | conflicts in `TextureVk.cpp` | Resets layout bookkeeping on acquire and export. Rewrites what `monado-ahb-layout-dawn` patches |
| 2 | dawn 355795 | open | conflicts, needs 357698 | Multi-layer SharedTextureMemory |
| 3 | chromium 8711072 | open, work in progress | conflicts in four files | Texture-array SharedImages for WebGPU layers. Upstream's removal of the per-frame stereo packing copy on Android OpenXR. Same goal as `monado-ahb`, different mechanism, same files |
| 4 | dawn 361235, dawn 361197, chromium 8872513 | work in progress | fuzz, fuzz, clean | Cache Dawn SharedTextureMemory on Android. 361197 supersedes the conditional reset in `monado-ahb-layout-dawn` and duplicates one line of 357698 |
| 5 | dawn 361195 | open | clean | Framebuffer cache 32 to 256. Helps only without `VK_KHR_dynamic_rendering` |
| 6 | chromium 8763848 | open | clean | WebGL MSAA with single-sample swapchains. Removes a low-end guard, so measure first |
| 7 | angle 8852609, angle 8966747 | merged after the ANGLE pin | clean, test file conflict | Qualcomm GLES workarounds. Matter only on ANGLE's GL backend |

## Linux desktop only

chromium 8510031 (WebGPU sessions with OpenXR on Linux), 8641284,
8641285, 8848919, 8844371, 8996708, and the direct-swapchain stack
8813943 to 8813947. These are the patches collected in
`utzcoz/chromium-webxr-linux`. Their code is under `IS_LINUX`.
chromium 8510030 (`trackedSources`) is platform neutral and applies, but
no device supports it yet.

## Not found

No Gerrit change adds `OCULUS_multiview`, multiview with MSAA in WebGL,
or an adaptive-trigger gamepad effect.

## Ours to send (28 December 2026)

Found by running the headset's driver off the headset
(`platform/pacific/graphics/driver-tests/offdevice/RESULTS.md`). Nothing below has
been sent.

| Project | What | State | Send when |
| --- | --- | --- | --- |
| Dawn | `vulkan_split_large_blocks` can cut between an `OpSampledImage` and its use, Dawn's validator rejects the shader and the device is lost. Every Qualcomm proprietary driver, since 8 December 2026 | Patch with unit test: [`../dawn-fixes`](../dawn-fixes/README.md). In the series as entry 4 | Now |
| Dawn | A standalone checkout does not compile with `is_official_build=true`: official builds empty `RAW_PTR_EXCLUSION` while `src/utils:raw_ptr_check` still runs (first error in `src/dawn/common/DynamicLib.h`) | Patch: [`../dawn-fixes`](../dawn-fixes/README.md). Applied by `openxr/scene/js/build.sh` | With the first, as a separate change |
| Dawn | On Adreno 530 drivers 512.384 and 512.415, `guard_control_flow_conditions` makes compute shaders with a constant array over 128 bytes fail to compile (LB-16). Dawn's own note asks for the toggle to be gated by driver version (crbug 595758504) | Reduced shaders in `driver-tests/offdevice/cts/cases` | After the headset confirms it (Gate 13 addendum, P1 to P3) |
| Dawn | On 512.384, a render pipeline with a hole before a used colour target crashes in `vkCreateGraphicsPipelines` (LB-15). Fixed by Qualcomm in 512.415 | `driver-tests/offdevice/cts/sparse.cjs` | After the headset confirms it (addendum P4). A report, not a patch |
| Chromium | On Android an instrumented (`chrome_pgo_phase = 1`) build never writes the browser process's profile: `NativeProfiling.dumpProfilingDataOfAllProcesses` reaches child processes only, and the browser process runs the OpenXR device and render loop. Read at the pin, 29 December 2026; upstream's own Android profile collection has the same gap | Patch, never compiled: `pgo-browser-profile.patch`, with a host stand-in in `test_profiles.py`. In the series as entry 12 | After a `pgo-gen` build compiles it and the headset shows `browser.profraw` |
| LineageOS | The six stand-alone fixes found by the link-time-optimised kernel build | `platform/pacific/linux44/lto-study` | After that kernel boots on the headset |

Not for PlayCanvas, Babylon.js or three.js: every failure found so far is reached
through valid WebGPU, so a change in one engine would hide it there and leave it for
the next page. The bind-sequence crash (LB-1) belongs below the engines as well: the
rebinding shim in `platform/pacific/graphics/driver-tests/bindfix.h` stops it in the
off-headset runs and has not run on the headset yet.
