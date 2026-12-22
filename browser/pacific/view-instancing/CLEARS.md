# Two Adreno 530 hazards for native WebGPU stereo

## Attachment load workaround

The Pixel HAL [lost layer zero on implicit clear](../../../vulkan/layer/README.md).
The optional adreno-clear.patch applies the same workaround after the
[Dawn rebase](README.md) without relying on an Android loader layer.

From this directory, with ANDROID_NDK_HOME set and the generated dawn.patch
already applied in a private Dawn tree, run

```sh
python3 -B test_clear.py "$SRC/third_party/dawn"
git -C "$SRC/third_party/dawn" apply "$PWD/adreno-clear.patch"
```

The patch matches the exact Qualcomm vendor, Adreno 530 device, API and
driver version. Both render pass APIs use the same cache logic. For view
mask 3 and one subpass, replace CLEAR loads with DONT_CARE and explicitly
clear the same writable aspects just inside the pass. Preserve LOAD,
read-only aspects, resolves and the aligned render rectangle. The cache
stores attachment slots. Each recording still supplies its own values.
Dynamic rendering, expand-resolve and multisampled-render-to-single-sampled
paths stay unchanged.

The host test compiled the patched functions against NDK Vulkan structures
with a recording stub. It covered both render pass APIs, device mismatches,
unsupported pass shapes, sparse color slots, depth and stencil, read-only
aspects, resolve sentinels and values changing across two recordings.
No full Dawn build or on-device result is available for this change.
Before enabling, repeat the inset scissor and depth-occlusion checks at
1× and 4× in both layers. Also check [frozen command replay](../../../docs/pacific-replay.md)
with changing frame IDs. Explicit clears address a different failure.
Keep this prototype off untrusted content.

## Cost of separate MSAA resolves

On proprietary Qualcomm devices [Dawn defaults to a workaround][quirk]
for resolving to a nonzero base layer or mip. Its [implementation][temp]
allocates a temporary texture and view at pass creation and copies to
the original target at pass end. The right eye in a two-pass render into
a two-layer array matches that condition. A 1280×1440 RGBA8 copy entails
7,372,800 logical bytes read and as many written per frame. At 37 fps
that is about 546 MB/s before compression, caching or padding. This is
an arithmetic estimate. It does not establish external DRAM traffic or
prove the workaround was active in a particular trace.

A single stereo view starting at layer zero avoids that condition. Keep
the workaround enabled. Measure the gap after the right render pass as
well as the pass timestamps. The copy may fall outside the latter.
Chromium's subsequent packing of the XR array is separate work.

[quirk]: https://dawn.googlesource.com/dawn/+/08ce7086e35ffafb3058289d36752e6a2882fb54/src/dawn/native/vulkan/PhysicalDeviceVk.cpp#1097
[temp]: https://dawn.googlesource.com/dawn/+/08ce7086e35ffafb3058289d36752e6a2882fb54/src/dawn/native/RenderPassWorkaroundsHelper.cpp#121
