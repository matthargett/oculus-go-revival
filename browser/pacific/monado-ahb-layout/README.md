# Keep the Monado atlas in GENERAL at Vulkan ownership handoff

The [direct AHB transport](../monado-ahb/README.md) shares the same
single-layer image between GLES and Dawn. The [local runtime
contract](../../../platform/pacific/monado/service/DIRECT-AHB.md)
requires GENERAL at both foreign ownership boundaries. Chromium's
[pinned AHB representation][ahb] starts access with both layouts
UNDEFINED. [Dawn][vk] can discard the prior contents on that path and
usually releases in the layout of the last use. A sync file orders work
but cannot correct the layout. This is a source-level mismatch. The
stock browser has no direct atlas and no measured performance result
for this change.

## Local patch set

Apply all three patches to matched private builds. The native descriptor
changes ABI. Regenerate the headers and rebuild all native consumers
together. There is no new JavaScript or wire feature.

1. `dawn.patch` adds a native, default-off field on the Vulkan begin
   descriptor. Enabling it requires initialized FOREIGN memory and a
   GENERAL pair. Record an unchanged GENERAL acquire followed by a local
   transition for copies or rendering. Reverse that order on eager
   release, including when one access spans several submissions. Return
   GENERAL in both end-state fields. Preserve the existing semaphore
   and submission. An already GENERAL image skips local transitions.
2. `chromium.patch` selects this policy for the opted-in
   `OpenXrMonadoAtlas` shared image with one RGBA8Unorm layer and exactly
   GLES2 read plus WebGPU read/write. It accepts [the GPU service's
   numeric PID suffix][pid]. The label is a policy hint, never a trust
   boundary. It rejects uninitialized atlas images and storage binding
   on that AHB. No browser command-line switch needs forwarding to the
   GPU process.
3. `blink.patch` preserves storage requests on the private eye array.
   For such requests, restrict the packed transport to RenderAttachment
   and its existing internal CopyDst. [Dawn maps][usage] the tested
   0x300 AHB usage to render, sample and copy capability. Storage would
   additionally require GPU_DATA_BUFFER. This Blink change applies to
   XR mailbox packing on all backends when storage is requested.

Start with the pins in [lock.json](lock.json). Run the verifier on
pristine sources before applying patches. It needs Python 3 with Dawn's
generator dependencies including Jinja2, patch, a C++20 compiler and
Vulkan headers. The final argument is the directory containing
`vulkan_core.h`.

```sh
D=$SRC/third_party/dawn
python3 -B verify.py "$SRC" "$D" "$VULKAN_INCLUDE/vulkan"
git -C "$D" apply "$PWD/dawn.patch"
git -C "$SRC" apply "$PWD/chromium.patch" "$PWD/blink.patch"
```

When combining with [view instancing](../view-instancing/README.md) and
the [missing-image guard](../missing-image/README.md), apply their source
patches before this set. The direct consumer controls opt-in through
`--enable-webxr-monado-ahb` and a matching runtime. Keep that mode
restricted to trusted local pages. Changing layouts does not revoke a
renderer mailbox or authorize a browser overlay.

## Checks and limits

The verifier hashes and patches private copies, generates real Dawn
headers and compiles extracted acceptance and transfer logic against
Vulkan and Chromium usage types. A host command recorder checks
ownership, layout order, repeated submissions, pending EndAccess work,
fallback, storage isolation, invalid inputs and reusing a wrapper.
The combined Dawn JSON also generated C/C++ declarations with the
view-instancing patch, and the Blink patch applied after the missing-image
guard. This is a host test. A full browser build and on-device validation
are outstanding.

Before enabling wider use, trace matching acquired slot IDs, queue
families, layouts and sync FD lifetimes from import through compositor
sampling. Verify an asymmetric marker and mid-tone ramps in both eyes
for direct-copy and format-conversion submissions. Compare overlay and
context-loss fallback. Test partial first writes and repeated slot use
with validation layers. Compare GPU timestamps and submission counts
against the ordinary packed path. Two extra local pipeline barriers
per non-GENERAL submission may cost time even without an extra submit.
The array packing work remains.

[ahb]: https://github.com/chromium/chromium/blob/b8b3d567f935b5119cf60ac377e3b9cfcc8bc657/gpu/command_buffer/service/shared_image/dawn_ahardwarebuffer_image_representation.cc#L81-L87
[vk]: https://github.com/google/dawn/blob/08ce7086e35ffafb3058289d36752e6a2882fb54/src/dawn/native/vulkan/TextureVk.cpp#L1678-L1869
[pid]: https://github.com/chromium/chromium/blob/b8b3d567f935b5119cf60ac377e3b9cfcc8bc657/gpu/ipc/service/shared_image_stub.cc#L699-L703
[usage]: https://github.com/google/dawn/blob/08ce7086e35ffafb3058289d36752e6a2882fb54/src/dawn/native/AHBFunctions.cpp#L123-L148
