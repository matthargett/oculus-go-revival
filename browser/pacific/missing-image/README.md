# Avoid a missing WebGPU destination abort

Run 272 hit the renderer assertion in [XRGPUMailboxSwapChain][produce].
The same abort appears in both Android logs. Chrome 162 build ID
1570ea534ba399ba reported two views and a foreground renderer with ANGLE
Vulkan. The launch timed out in Runtime.evaluate. Before the assertion
the Monado trace had completed frames 1–299 and requested 300. Warp
records 537–638 retained frame 299's target timestamp of 179023450301 ns
for 1.418 s between the first and last warp starts. This interval
includes crash reporting and log delivery. It is not a GPU timing.

A retry completed 403 stereo callbacks and exited. It used a different
renderer source hash. The logs contain no failing frame's layer IDs, no
GPU reset at the assertion and no evidence identifying a particular
timing change as the trigger.

## Failure path

1. [Blink][binding] renders into a local array. Only at [frame end][array]
   does it try to acquire a destination for the packed stereo copy.
2. The [session][session] rejects an empty image vector. A nonempty vector
   can still contain only a camera, a base image or old composition
   layers. Android [supports a layer manager][gles] even for a single
   WebGPU projection. [Layer updates and frame data use different
   Mojo pipes][pipes]. When the composition list is empty the [OpenXR
   binding][populate] exports a base image. It can also omit an inactive
   layer. A late layer update could explain a startup mismatch, but
   frame 299 gives no positive evidence of such a transition.
3. [ImportUnowned][import] constructs a new object for each exported
   entry. [Looking up an absent layer ID][lookup] returns the manager's
   empty record. The fatal check occurs before mailbox association. A
   missing projection ID or a reset manager explains the failure.
   The logs cannot distinguish them.

## Private source change

The patch targets [Chromium b8b3d567f935b5119cf60ac377e3b9cfcc8bc657][session].
Check in a scratch directory with Python 3, patch and a C++20 compiler.
Apply the change only to a private build tree.

```sh
python3 -B test.py "$SRC"
git -C "$SRC" apply "$PWD/missing-image.patch"
```

For a shared WebGPU session, let pending backend layer updates run first.
After base image mapping, require a live image for every active projection.
Skip an unavailable frame before page callbacks, pair GetFrameData with a
[missing submit][submit] and request the next frame through the ordinary
visibility and callback checks. This keeps valid static layers optional.
If the destination instead disappears after script runs, suppress the
layer update. Still discard the source, end the wrapped chain and
preserve any other layers' submissions. Never copy into another layer,
reuse an old mailbox or publish its fence.

The host test verifies all changed files against hashes. It compiles
the changed image manager, admission, acquisition and end-of-frame logic
with stubs for IPC, script and graphics calls. It exercised empty, stale,
camera plus stale, null and late-missing images, correct
fallback mapping, retry, normal direct and format-converting copies,
unqueried frames and a WebGL control. The patch also adds
`XRLayerSharedImageManagerTest.RequiresCurrentImageForMatchingLayer`
to Blink's unit tests. Neither a complete Chromium build nor a device
run of this patch has been performed.

## Device verification

Capture Chrome's xr trace category across repeated session starts,
projection replacements, visibility transitions and exits.
`XRSession::MissingWebGPUProjectionImage` records the expected layer and
count before dispatch. `XRGPUMailboxSwapChain::MissingImage` reports
loss at the later lookup. Correlate with the OpenXR layer sequence and
the exported layer IDs. Require one missing submit per skipped frame,
no stale presentation and recovery on the next valid frame. If the
producer never resumes delivering that layer, this change cannot restore
the missing images. Compare identical renderer hashes across runs.

[produce]: https://github.com/chromium/chromium/blob/b8b3d567f935b5119cf60ac377e3b9cfcc8bc657/third_party/blink/renderer/modules/xr/xr_gpu_swap_chain.cc#L173-L187
[binding]: https://github.com/chromium/chromium/blob/b8b3d567f935b5119cf60ac377e3b9cfcc8bc657/third_party/blink/renderer/modules/xr/xr_gpu_binding.cc#L139-L153
[array]: https://github.com/chromium/chromium/blob/b8b3d567f935b5119cf60ac377e3b9cfcc8bc657/third_party/blink/renderer/modules/xr/xr_gpu_texture_array_swap_chain.cc#L53-L89
[session]: https://github.com/chromium/chromium/blob/b8b3d567f935b5119cf60ac377e3b9cfcc8bc657/third_party/blink/renderer/modules/xr/xr_session.cc#L2392-L2451
[gles]: https://github.com/chromium/chromium/blob/b8b3d567f935b5119cf60ac377e3b9cfcc8bc657/device/vr/openxr/android/openxr_graphics_binding_open_gles.cc#L666-L668
[pipes]: https://github.com/chromium/chromium/blob/b8b3d567f935b5119cf60ac377e3b9cfcc8bc657/device/vr/openxr/openxr_render_loop.cc#L422-L427
[populate]: https://github.com/chromium/chromium/blob/b8b3d567f935b5119cf60ac377e3b9cfcc8bc657/device/vr/openxr/openxr_graphics_binding.cc#L452-L489
[import]: https://github.com/chromium/chromium/blob/b8b3d567f935b5119cf60ac377e3b9cfcc8bc657/gpu/command_buffer/client/client_shared_image.cc#L824-L828
[lookup]: https://github.com/chromium/chromium/blob/b8b3d567f935b5119cf60ac377e3b9cfcc8bc657/third_party/blink/renderer/modules/xr/xr_layer_shared_image_manager.cc#L44-L56
[submit]: https://github.com/chromium/chromium/blob/b8b3d567f935b5119cf60ac377e3b9cfcc8bc657/third_party/blink/renderer/modules/xr/xr_frame_provider.cc#L872-L881
