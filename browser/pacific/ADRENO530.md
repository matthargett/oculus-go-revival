# ChromePublic 162 on a Pacific Android 14 RAM boot

Two offline launches tested the [pinned browser and probe](README.md).
The guest provided the companion service and a read-only arm64 system
runtime manifest. The XR device classification was off. There was no
Play services installation, browser GPU override or sandbox exemption.

| Check | Baseline | OpenXR diagnostic |
| --- | --- | --- |
| Secure loopback origin | yes | yes |
| WebGL2 renderer | ANGLE, Adreno 530, GLES 3.2 | same |
| WebGPU default and compatibility readbacks | 2 of 2 | 2 of 2 |
| Disclosed WebGPU backend | hidden | Vulkan on Adreno 530 |
| Fallback adapter | false | false |
| Reported maximum 2D texture dimension | 16,384 | 16,384 |
| Immersive VR query | true, provider unconfirmed | true, forced OpenXR |
| XRGPUBinding constructor exposed | no | yes |
| WGSL readback from adapter requested for XR | skipped | passed |
| Immersive session requested | no | no |

The diagnostic used `run-chrome.sh openxr`. Chromium's loader selected
`/odm/etc/openxr/1/active_runtime.aarch64.json` and created an instance.
The runtime reported its 3DoF mode and 72 Hz display selection. The
[provider][provider] first [creates and destroys a temporary instance][instance].
The page stopped at `session:requires-user-gesture`. A human still needs
to request immersion and confirm the browser permission, followed by
verification of both eyes and pacing. The baseline's immersive query can
also succeed via [Cardboard][mobile]. It establishes no OpenXR provider
selection on its own.

## Why a Dawn validation error can coexist with working Vulkan WebGPU

The GPU process logged `Validate adapter failed` on both launches.
The [Dawn shared context][message] invokes [Graphite's Android adapter
callback][graphite], which [checks a distinct Vulkan policy][route].
The [Qualcomm branch][qualcomm] requires the device name `Adreno (TM) 630`
and a driver value greater than `VK_MAKE_VERSION(512, 444, 0)`. This
guest reports `Adreno (TM) 530` and 2149056512, equivalent to
`VK_MAKE_VERSION(512, 384, 0)`. It fails both conditions.

The [WebGPU decoder][decoder] uses a separate selection path. The
[driver checks](GATES.md) and successful device requests and readbacks
explain why JavaScript WebGPU still worked. Keep both policies enabled.
A WebGL renderer string or a shared-context warning alone cannot identify
the WebGPU adapter.

[provider]: https://github.com/chromium/chromium/blob/b8b3d567f935b5119cf60ac377e3b9cfcc8bc657/components/webxr/android/openxr_device_provider.cc#L40-L66
[instance]: https://github.com/chromium/chromium/blob/b8b3d567f935b5119cf60ac377e3b9cfcc8bc657/components/webxr/android/openxr_platform_helper_android.cc#L123-L135
[mobile]: https://github.com/chromium/chromium/blob/b8b3d567f935b5119cf60ac377e3b9cfcc8bc657/chrome/browser/vr/chrome_xr_integration_client.cc#L139-L171
[message]: https://github.com/chromium/chromium/blob/b8b3d567f935b5119cf60ac377e3b9cfcc8bc657/gpu/command_buffer/service/dawn_context_provider.cc#L1029-L1037
[graphite]: https://github.com/chromium/chromium/blob/b8b3d567f935b5119cf60ac377e3b9cfcc8bc657/gpu/ipc/service/gpu_init.cc#L1473-L1494
[route]: https://github.com/chromium/chromium/blob/b8b3d567f935b5119cf60ac377e3b9cfcc8bc657/gpu/vulkan/vulkan_util.cc#L166-L199
[qualcomm]: https://github.com/chromium/chromium/blob/b8b3d567f935b5119cf60ac377e3b9cfcc8bc657/ui/gl/gl_switches.cc#L832-L839
[decoder]: https://github.com/chromium/chromium/blob/b8b3d567f935b5119cf60ac377e3b9cfcc8bc657/gpu/command_buffer/service/webgpu_decoder_impl.cc#L1779-L1848

## Which flags matter

Run 227 repeated the comparison with the [alternating canvas test](README.md).
The helper uses the same offline startup options throughout.

| run-chrome.sh argument | Binding exposed | Successful OpenXR instance in log | Passing canvas frames | Backend name |
| --- | --- | --- | ---: | --- |
| none | no | no | 4/4 | hidden |
| binding | yes | no | 6/6 | hidden |
| provider | yes | yes | 6/6 | hidden |
| openxr | yes | yes | 6/6 | Vulkan |

Each count checks the GPU and 2D copies of two frames per adapter request.
The binding-only run demonstrated why a JavaScript constructor and an
XR-compatible device request cannot establish which runtime is active.
The provider mode forces OpenXR and enables the binding without WebGPU
developer features. The openxr diagnostic also enables those features
to expose the backend name. Keep developer features off for routine use.
