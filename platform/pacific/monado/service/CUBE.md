# Opt-in Pacific cube layers

Monado's default main compositor in this revision cannot render cube
layers. On this Go, the allocator also rejects Android hardware buffers
with the GPU_CUBE_MAP usage bit. The standalone allocation probe can
allocate a 256×256 RGBA8 array with six layers and GPU sampling or color
attachment usage. Adding GPU_CUBE_MAP makes the same request fail.

Use `PACIFIC_CUBE=1 bash build.sh "$OUTPUT"` and restage both halves.
The client exposes a local Vulkan cube-compatible image or a GLES
cubemap. At image release it issues a GPU copy of all six faces into
an ordinary 2D array. The OpenXR fence covers the copy. Nothing is
copied when reusing a released image or rendering ordinary layers.
The Vulkan teardown fences the last copy before destroying the image.

The compositor uses a 2D array view and explicit cube face selection.
It reuses the equirect2 vertex shader's view and layer rotation. The ray
is a direction with homogeneous w=0, so head translation has no effect.
The compute layer path is disabled in this build because its descriptors
accept single-layer views only.

The experiment supports a single nonprotected color cube per swapchain
with one mip and one sample. GLES requires image storage and image copy.
It consumes an extra cube-sized allocation per image and does not filter
across face edges. Test with both APIs using the curved clients in
openxr/layer-test. Only the negative Z sky face has the expected color,
so green in the forward view indicates a failure. The complementary
faces clients check the other five as well. Static captures cannot
verify dynamic rotation, seamless edges or repeated image reuse.
