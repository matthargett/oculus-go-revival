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

The HAL opens the digest-pinned, unchanged Pixel driver at a second
path in the same vendor namespace. Four instance dispatch slots change.
Enumeration appends one revision-1 extension and respects short output
arrays. Device creation consumes that one name in a temporary copy,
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
