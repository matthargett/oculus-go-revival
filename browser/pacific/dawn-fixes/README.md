# Dawn fixes carried in the series and meant for upstream

Fixes to Dawn itself that are not specific to this headset. Each is written against
Dawn's tip and applies at the browser's pin (`08ce7086`).

## split-large-blocks-sampled-image.patch

Dawn turns the workaround `vulkan_split_large_blocks` on for every Qualcomm proprietary
Vulkan driver (since 8 December 2026). It cuts long basic blocks with a never-taken
branch. The cut could land between an `OpSampledImage` and the texture instruction that
uses it, which SPIR-V forbids. Dawn's own validator then rejects the shader, pipeline
creation fails with an internal error, and the page loses its device.

The patch holds the cut back until the sampled image has been used.

How it was found and checked (28 December 2026):

- Found by the WebGPU conformance tests run against the headset's driver off the
  headset (`platform/pacific/graphics/driver-tests/offdevice`). The test case is in the
  patch's commit message. The driver never sees the shader; the failure is in Dawn.
- The new unit test fails on unpatched Dawn, showing the cut between the two
  instructions, and passes with the patch. All 1,482 `SpirvWriter*` unit tests pass.
- With the patch and the workaround left on, the conformance case compiles and no
  longer loses the device.

Not checked: Dawn's end-to-end tests, and any run on real hardware.

The patch file starts with the commit message intended for Dawn's code review.
