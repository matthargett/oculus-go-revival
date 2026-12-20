# Experimental Dawn Vulkan client for Prism 14

Prism normally selects Dawn's OpenGLES backend to import EGLImages.
This diagnostic selects Vulkan explicitly and leaves Dawn validation
enabled. It uses the same WGSL, two 640×720 source passes and separate
1280×1440 resolves. Each pass draws once per eye. This path does not
enable hardware multiview or advertise any new WebGPU features.

## Build

Use the existing Prism 14 SDK environment and verified
[Dawn inputs](../../scene/dawn/README.md). The optional branch checks the
ARM64 library against the pinned SHA-256. Use the usual client key.
From the Prism 14 directory run

```sh
bash dawn-vk/check.sh
export XR_RENDER_WIDTH=640 XR_SHADOW_CULL=1 XR_DETAIL=1 XR_BEAM_LOD=1
export PACIFIC_PANEL_NATIVE=1
PACIFIC_DAWN_VULKAN=verify ./clients.sh dawn
```

Install `prism14-full-dawn.apk` only in the isolated guest with the
Vulkan-enabled Pacific runtime and broker. Launch the same application
`org.gorevival.xr14.dawn/org.gorevival.xr14.PrismSurface`. Do not mix the two APKs in
one process. Check the `GoDawn`, `Prism` and `PacificXR` log tags for
the Vulkan adapter, matching OpenXR instance and device, four source
draws, two resolves and one submission containing both resolves.

The verification build requests transfer-source usage at swapchain
creation. Use a Pacific runtime that accepts this flag for Vulkan. The
older runtime rejected it with `XR_ERROR_FEATURE_UNSUPPORTED` even though
its eye allocations included `VK_IMAGE_USAGE_TRANSFER_SRC_BIT`. Treat
that error as an unsupported test and avoid reading those images.

On frames 8 and 28 it copies both **acquired OpenXR images**
to host-visible staging memory before release, restoring the color
attachment layout and waiting on a fence. It requires full opacity, at
least half the pixels lit, different left/right pixels and a changing
hash in both eyes. See `DVK acquired XR eyes` and expect `ok=1` twice.
This detects some stale, mono and blank-frame failures. It cannot prove
optical alignment, lens orientation or presentation on the panel.

For timing, rebuild with `PACIFIC_DAWN_VULKAN=1 ./clients.sh dawn`.
That binary omits the diagnostic copy and readback. The default setting
`0` keeps the existing GLES implementation. Each build replaces the
same output APK.

## Optional early command encoding

Set `PACIFIC_DAWN_ENCODE=1` alongside `PACIFIC_DAWN_VULKAN=verify` and
check for `DVK pre-encode enabled` and both eye checks. Compare timing
with `PACIFIC_DAWN_VULKAN=1` and `PACIFIC_DAWN_ENCODE` set to 0 (default)
and 1, holding shader settings fixed. This moves CPU work outside the
queue reservation. It leaves the six draws and their targets unchanged.

At the pinned Dawn revision, [Finish](https://github.com/google/dawn/blob/8160642ae8abc4f428f909e7d8aecfda7bd05dcb/src/dawn/native/CommandEncoder.cpp#L2415-L2451)
retains the [CPU command stream](https://github.com/google/dawn/blob/8160642ae8abc4f428f909e7d8aecfda7bd05dcb/src/dawn/native/CommandBuffer.cpp#L43-L52).
These direct passes reference existing Dawn resources and the stand-in.
[Queue::SubmitImpl](https://github.com/google/dawn/blob/8160642ae8abc4f428f909e7d8aecfda7bd05dcb/src/dawn/native/vulkan/QueueVk.cpp#L105-L115)
records the Vulkan commands. Keep the library hash check and re-audit
these assumptions before changing Dawn or adding new pass types.

Encoding now precedes both acquisitions. On failure the frame-local
command buffer is discarded and only successfully waited eyes are
released. Uniform uploads, target selection, submission, event processing
and optional verification still run with both eyes held.

## How it shares the eyes

The [pinned backend](https://github.com/google/dawn/blob/8160642ae8abc4f428f909e7d8aecfda7bd05dcb/src/dawn/native/vulkan/DeviceVk.cpp)
creates a single universal queue. Dawn's public Vulkan interface at this
revision lacks direct same-device import of a plain OpenXR VkImage.
The static library's private proc resolver routes instance and device
creation through `XR_KHR_vulkan_enable2`. It passes the original system
resolver to the runtime and checks the physical device and queue. No
system dispatch table or other application's libraries are modified.

The final two WebGPU passes target a single write-only stand-in texture.
It costs at least 7,372,800 bytes of logical storage. It is never sampled.
When Dawn records each [render pass](https://github.com/google/dawn/blob/8160642ae8abc4f428f909e7d8aecfda7bd05dcb/src/dawn/native/vulkan/CommandBufferVk.cpp)
the resolver binds a framebuffer made for the same pass with the actual
acquired eye as its attachment. The application owns these views and
framebuffers. The runtime owns the eye images and their memory. The
stand-in's image and memory always remain Dawn's. The ordinary path
performs no copy or readback of the rendered eyes.

The adapter checks RGBA8, single sample, whole-eye area, one color
attachment, clear/store operations and initial/final color attachment
layouts. The runtime reserves the queue while the app holds its eyes.
A barrier orders previous memory access before color writes. The
resolver verifies both resolves are in the same submitted command buffer
on that queue before the caller releases the images. A guard failure
stops the frame. The client releases each successfully waited eye even
if the next wait, draw or first release fails. It submits no layers for
that frame. Shutdown drains work before destroying views and framebuffers.

This relies on the pinned native Vulkan backend, legacy render passes,
synchronous command recording on the calling thread and the Pacific
runtime's queue contract. Do not enable it for other drivers, dynamic
rendering, arbitrary WebGPU programs, or different eye sizes without
rechecking these assumptions. Re-run the host tests and both hardware
checks after a Dawn update.

WebGPU's first rendered row is the top of a Vulkan eye. The shared WGSL
source expects the first row to point down in the GLES texture. The
Vulkan client reverses the up and down FOV tangents before upload so
its first row points up. The host test checks both asymmetric views
at all row boundaries against the native Vulkan ray convention. For
a resting level headset, compare the paired ceiling highlights reported
by `DVK ceiling` in the top and bottom regions. A screen capture is an
independent check after the compositor has applied its own transform.

For the full `verify.sh` audit, build the regular apps and runtime first.
Build Dawn last and export `PACIFIC_DAWN_VULKAN` with the same value
when running the audit so its dependency and scratch-source checks
select the matching backend.

## Separate-draw eye uniform

The scene and bounce draws already bind a separate 128-byte uniform
buffer per eye. Set `PACIFIC_DAWN_EYE_UNIFORM=1` with the Dawn Vulkan
client to read that eye index directly in each fragment. The build
removes the flat integer output and uses first instance zero for both
eyes. Eye selection, draw count and sample locations are unchanged.
The optional build leaves the GLES WGSL untouched. The default is
`0`, which retains the original first-instance varying.

Compare verification builds before timing. Check the `DVK eye uniform`
marker, both eye hashes, ceiling diagnostics, then repeat without
readback. A native program comparison can establish whether the
compiler removed an LDLV instruction. Flat varying loads, cache events
and private register spills are distinct measurements.

## Isolate fragment extrema on one development device

On the tested build the Dawn Vulkan scene shader has 494 floating-point
comparisons. 321 are condition-5 comparisons with matching source operands.
Dawn GLES has 170 comparisons and only one of that form. This pattern
is consistent with extra handling of NaNs. Counting instructions alone
cannot identify the source or predict the time saved.

The optional `PACIFIC_DAWN_EXTREMA=1` experiment changes the SPIR-V passed
to the Vulkan device for this one Prism client. It requires the pinned
Dawn Vulkan path. It operates on a private copy at shader creation and
does not modify Dawn, the loader, the system driver or any other process.
It recognizes single-entry fragment modules with a GLSL.std.450 import.
It replaces NMin, NMax and NClamp with FMin, FMax and FClamp using
[the Khronos instruction numbers](https://github.com/KhronosGroup/SPIRV-Headers/blob/main/include/spirv/unified1/GLSL.std.450.h).
Look for `DVK extrema` with nonzero counts to confirm a substitution.
Only validated input from the pinned compiler is in scope. The word
walker is not a validator for external files.

These operations can differ on NaNs. Parallel rays and zero divisors
deserve particular attention. The [WGSL finite math assumption](https://www.w3.org/TR/WGSL/#floating-point-evaluation)
does not establish image equivalence at these boundaries. Keep the switch
off for compatibility, conformance work and untested content.

For a two-pose comparison use two separate `PACIFIC_DAWN_VULKAN=verify`
builds with `PACIFIC_DAWN_COMPARE=1`. Use the headset off the face in a
temporary guest. The only synthetic frames are 8 and 28, which use fixed
view and animation data. Set `PACIFIC_DAWN_EXTREMA` to 0 and then 1.
Check both acquired-eye hashes as well as the stereo and validation
results. Matching hashes at two poses cannot prove universal equivalence.
Remove `PACIFIC_DAWN_COMPARE` before timing with `PACIFIC_DAWN_VULKAN=1`.
