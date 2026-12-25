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
