# Vulkan format lists in the arm64 Pacific RAM guest

The Pixel vendor library used by the guest does not enumerate
`VK_KHR_image_format_list`. A client explicitly requesting that name
failed device creation. ANGLE's Vulkan renderer logged the missing name
during initialization. That is independent of WebGL multiview policy.

## Where support lives

We compared the Go guest library with the arm64 OnePlus 5 family
[Lineage vendor snapshot](https://github.com/TheMuppets/proprietary_vendor_oneplus_msm8998-common/tree/de920245bb19635422643ba46d4c6e03a6cd6668).
These are host AArch64 ELF virtual addresses, in hex. Neither library
nor disassembly is included. Use llvm-readelf -n and -r, and
llvm-objdump -d -C on private inputs.

| HAL | Build ID | Extension string / relocation | Construct sType / compare / branch destination |
| --- | --- | --- | --- |
| msm8996 | 6d49c7cf2544f53b9dba66b054c11668 | 21aaf / 184038 | 981a4 + 981c4 / 981dc / 98238 |
| msm8998 | 5b6f1c4e8e9b906b1fa6970431f3736b | 19ba3 / 161cb8 | 9af68 + 9af8c / 9afd4 / 9b04c |

Both vkCreateImage paths compare against 1000147000, the structure type
for [VkImageFormatListCreateInfo](https://docs.vulkan.org/refpages/latest/refpages/source/VkImageFormatListCreateInfo.html).
On msm8996 the branch reads the count at offset 16, checks for zero and
computes four bytes per entry. This is stronger evidence than a string
match. It does not establish conformance, support on other phones or a
performance benefit. There is no new GPU instruction to port for this
API. The extension has no new commands. A driver may retain a conservative
allocation when the application limits the view format set.

## Run the experiment

Build the [display volume](../../linux44/COMPOSER.md) first. Use
NDK 30.0.16248370 and squashfs-tools 4.7.5. Keep the input, output
and vendor binaries private.

```sh
bash build.sh "$PRIVATE/sdm/display.sqfs" "$PRIVATE/formats/display.sqfs"
```

Use this new file for both the allocator input and the display.sqfs
upload. Append `--format-lists` to the `--sdm-extension` activities
profile. The two digest checks deliberately reject other volumes.
Run the [capability APK](../../monado/service/caps) before the browser.
The default boot remains unchanged. A reboot removes both the adapter
and the guest.

The format-list profile also includes [provoking vertex support](PROVOKING.md)
for the exact Pixel driver. For the original behavior add `--no-provoking-vertex`
both when building this volume and when invoking lineage_lab.py.
The mapper test below selects its pinned digest from the input profile.

The HAL opens the digest-pinned, unchanged Pixel driver at a second
path in the same vendor namespace. The format-list handling uses four instance dispatch slots.
It appends the revision-1 format-list extension and respects short output
arrays. Device creation consumes the name in a temporary copy,
retaining other extensions, layers and allocation callbacks. For the core and KHR
physical-device image-format queries, omit just the list hint. Forward
all other nodes, including external-memory options, and preserve the
driver's result and limits. The stack copy leaves the caller's chain
unchanged. Image creation still passes its full list to the driver.
Memory requirements, bindings and views go to the original implementation. All arm64 guest clients
using Android's Vulkan loader get the same behavior. This does not
change Android 7, other ABIs, or a client using its own ICD.

This is an opt-in interoperability test. Do not generalize to another
driver, to protected content or to release images without image-format
CTS, render-to-view readback and external image coverage.

## Why the query needs separate handling

In run 254 the first adapter changed only enumeration and device creation.
All nine list-bearing physical-device queries returned -11. With the list
removed only from the query, all nine queries and subsequent list-bearing
image creations succeeded. Empty, one-format and two-format lists each
worked for 2D, two-layer and six-face images. The five local render tests
read 128 for linear RGB and 188 for sRGB and found zero out-of-tolerance
pixels. These cases alone do not establish Dawn import support. The
browser lost its WebGPU device on readback during that run.

The new query filter handles all prefix types in Vulkan-Headers 1.3.296.
An unknown node before the list stays with its original chain. No
additional formats are synthesized. Use `bash test.sh` to check both
dispatch slots, unchanged inputs, external-memory ordering and negative
results against the host mock. Use the capability app to test actual
render output and the Android hardware-buffer path separately.

## Isolate the Android cube allocation rejection

Android 14's [Gralloc1 mapper adapter](https://github.com/LineageOS/android_hardware_interfaces/blob/lineage-21.0/graphics/mapper/2.1/utils/passthrough/include/mapper-passthrough/2.1/Gralloc1Hal.h)
rejects GPU_CUBE_MAP and GPU_MIPMAP_COMPLETE before calling the allocator.
The guest mapper mirrors that logic. AArch64 address 0x3980 loads usage,
0x3984 tests mask 0x06000000 and 0x398c returns BAD_DESCRIPTOR (1).
This explains why six-layer RGBA8 succeeded with usage 0x300 but failed
with 0x2000300. No Adreno shader opcode is involved in that decision.

For a private RAM trial only, build the format-list volume above and run

```sh
python3 mapper-test.py "$PRIVATE/formats/display.sqfs" "$PRIVATE/cube/display.sqfs"
```

The output directory must exist. The tool checks both input digests,
changes the single mask to 0x04000000 and verifies both mapper and
volume readbacks. Use the new display.sqfs at build and upload time and
add `--mapper-cube-probe` alongside `--format-lists`. Leave it off for
other activities. The change applies to every client of this temporary
mapper. Do not install this volume or assume arbitrary cube requests
are safe on the legacy allocator.

In run 254, both sampling and sampling plus color attachment succeeded
for a 256-square six-layer RGBA8 cube. Both reported stride 256 and
six layers. The external query reported the same usage 0x10000300
with and without the Vulkan cube flag. An allocation alone cannot prove
addressing, valid image contents or agreement between APIs. Check all
six faces on both bindings before considering an allocator implementation.

## Would the Snapdragon 835 code improve either path?

Disassemble `vkGetPhysicalDeviceImageFormatProperties2` for both build
IDs above. The input chain walk recognizes 1000071000 (external image
format info). Other types take the unsupported-format path. Both loops
advance through the chain and preserve that error. The KHR entry point
branches to the core PLT entry.

| HAL | Loop and type compare | Reject unknown input | Test result | KHR branch |
| --- | --- | --- | --- | --- |
| msm8996 | ab72c, ab738 | ab720 sets −11, ab734 selects it, ab73c skips the recognized handler | ab77c | aedb0 |
| msm8998 | a4e80, a4e84 | a4e88 branches to a4eb8, setting −11 | a4ed8 | a516c |

Neither loop checks 1000147000 as image creation does. Transplanting
the donor query would preserve the problem. Skipping unknown nodes
with a single branch change would lose error checks for unrelated
requests. The adapter removes only the list hint. In run 255, nine
queries, nine allocations and 15 views passed. Six imports included
one and two layers, with an external-only control and both list orders.
All eleven 128 × 128 render checks passed without a pixel mismatch.

Compare the two `libadreno_utils.so` files with `llvm-nm -D -S --defined-only`
and `llvm-objdump -d`. Both have equal virtual and file offsets in .text.
In Pixel f259e5ef91929722a096f966c3ff50e7 and OnePlus
2b3fa306c366215399aa532f5a38e130, ten of fourteen shared exported
a5x_ functions have identical bytes. In particular, `a5x_get_slice_alignment`
at d3d8 and c09c returns 4096 in both. Surface padding, LRZ width and
height, and UBWC block size differ in bytes. This does not demonstrate
identical layouts or explain a rejection before the allocator runs.

Run 255 passed all 464 Vulkan rays across six faces and both eyes
on direct import. Direct GLES import crashed inside libGLESv2_adreno.so
at offsets 0x1bec64 and 0x12cbd0 on cube storage import. Keep the GLES
face copy. Neither finding suggests changing shader instructions.
