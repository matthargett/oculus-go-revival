# Provoking vertex on the Adreno 530

The Pixel Vulkan HAL lacks [VK_EXT_provoking_vertex][pv]. This is one
reason [ANGLE's Vulkan renderer][angle] caps the guest at ES 2.0.
The native GLES driver can use the last vertex of a primitive for flat
shading. The public [Freedreno A5xx description][a5xx] specifies bit 10
of PC_PRIMITIVE_CNTL (register 0xe384) for this operation.

The arm64 format-list HAL programs that hardware bit at graphics
pipeline creation. It leaves the ordinary guest, loader,
shader compiler and Qualcomm library unchanged. There is no per-draw
callback, index rewriting or extra GPU pass.

## Scope and checks

Use only the existing private Pixel 2016 display input and an isolated
Android 14 RAM guest. The [format-list build instructions](README.md)
apply. Run from this directory with NDK 30.0.16248370, then compare the
printed SHA-256 with the tested output before staging the guest.

```sh
bash test.sh
bash build.sh "$PRIVATE/sdm/display.sqfs" "$PRIVATE/pv/display.sqfs"
```

| Input or output | SHA-256 |
| --- | --- |
| Original display | `4cd09a91c74917d743c53b5df7d0cd7df6e5a6db82bf5d024e65175b37146269` |
| Pixel Vulkan ICD | `f6458b294b40e0d60cb89b831207969896e7082d074b357b9705543526997075` |
| Format lists alone | `fec7838d665cd478aad02fbcd2da2f8232d44e0d522e141a85c4e4f015551a56` |
| Format lists with provoking vertex | `b30484bd300d1b3080a7da67911c95c6cde04afcee2ad23d8d95e6bd4741d278` |
| Format lists and mapper probe | `eaec520a77c220a7533f37c2b988f57d735d16e0f22c6ea9a7f2b8ad99c7d9df` |
| Provoking vertex and mapper probe | `082be7339221a6375c8b1d8e343a8d6e852ba13612b93d4752dae0e40667e2a4` |

Only the `--format-lists` profile includes this support by default.
Use `--no-provoking-vertex` with both build.sh and lineage_lab.py
to reproduce the original format-list profile. The separate
`--mapper-cube-probe` experiment accepts either input and checks
the corresponding output. Do not distribute any of these volumes.

The adapter checks the driver's HMI offset, GNU build ID, two dispatch
addresses, vendor 0x5143, device 0x05030004 and driver 0x80180000. The
adapter reports last-vertex and per-pipeline support through both core and
KHR physical-device queries. It leaves both transform-feedback preservation
flags false. The guest lacks VK_EXT_transform_feedback. The device wrapper
consumes the extension names and keeps the caller's feature chain intact.

## Why per-pipeline state works here

Use llvm-readelf and llvm-objdump from the NDK on the **private** driver
with build ID `6d49c7cf2544f53b9dba66b054c11668`. These offsets are relative
to that ELF image. They do not describe the 835 driver or another release.

| Location | Evidence |
| --- | --- |
| 0x99bf0, 0xcd530 | The graphics creator allocates a 0x1010-byte object per output handle. The pipeline vtable starts at 0x188630. |
| 0xdc9ac, 0x107e30 | Compiled shader data and per-pipeline state are separate. The graphics pipeline owns its packet allocation at +0xaa0. |
| 0x109108–0x10912c, 0x1321d4 | The state allocation holds the byte extent at +0xe0 and CPU mapping at +0x100. |
| 0x10c3a4, 0x10c408 | The driver keeps CPU mirrors at +0xa64 and +0x570. Bit 8 is primitive restart. |
| 0x10a278, 0x10a27c | The draw stream starts at +0xab0. Its fourth type-4 packet writes 0x40e38401 followed by the mirror value. |
| 0x10acf0–0x10ad10 | When present, a second stream at +0xbe8 has the same packet sequence and its own mirror. |
| 0x107d28–0x107d60 | The pipeline destructor releases its state allocation. |

Both Vulkan dispatch paths feed one batched pipeline creation call. Once
the driver returns, the adapter checks each non-null LAST handle before
returning it to the application. It verifies the owner, allocation type,
bounds, adjacent streams, all four packet headers and both mirror values.
Only then does it set bit 10 in both the mirror and its packet. It does
not write to cached shader objects. FIRST and omitted modes retain the
vendor state.

A mismatch destroys the unverified LAST handle with the original
allocator, clears its output slot and returns failure. Other valid
handles in the batch remain valid. `PacificProvoking` logs the first
successful writes and any refusal. Stages 1–7 identify object, owner,
allocation, extent, stream location, header or mirror mismatches,
respectively. Treat any refusal as a failed experiment.

## Validation

The [Android 14 loader][loader] initializes the device table by
[asking vkGetDeviceProcAddr for itself][table]. Returning the original
driver function from this second lookup bypassed the graphics hook. In
the first RAM trial feature queries and device creation all succeeded,
yet every LAST triangle rendered with the FIRST color. Six trials each
had 2,304 wrong pixels out of 24,576. All default and FIRST pixels were
correct. The adapter now preserves its wrapper on the second lookup.
The host test explicitly follows that path.

Host mocks cover enumeration with truncated arrays, both feature and
property aliases, caller-owned inputs, an unsupported device, unsupported
transform feedback, batches, partial failure, single and dual streams,
preservation of neighboring bits and every refusal stage. Rebuilding
with the opt-out reproduced both original digests. Repeat builds of the
new profiles produced identical bytes.

RAM run 262 on Android 14 passed all six readbacks from the
[separate sample](../provoking-test/README.md). Linked, instance and
device dispatch paths each produced the expected colors for direct and
indexed draws. The test alternated three modes in one render pass across
144 draws. None of 147,456 pixels differed. Both streams logged 0x408
and 0x508, preserving restart when enabled.

Run 263 repeated all six readbacks with the cube mapper profile on
the same Go. The combined volume reproduced the same six results.
The regression covers provoking vertex with the cube mapper. New cube
image formats would require separate tests.

On both runs, the Android 14 r10 CTS group dEQP-VK.rasterization.provoking_vertex.*
produced all 63 case results per run. All 20 supported combinations passed
without warnings or waivers. The four modes were default, first, last
and per_pipeline. Each ran line lists and strips and triangle lists,
strips and fans. Of the remaining cases, 28 required geometry shaders
and 15 required transform feedback. This result is limited to that
group. It does not establish Vulkan conformance, browser coverage,
multiview or line-rasterization support.

[pv]: https://docs.vulkan.org/refpages/latest/refpages/source/VK_EXT_provoking_vertex.html
[a5xx]: https://android.googlesource.com/platform/external/mesa3d/+/refs/heads/main/src/freedreno/registers/adreno/a5xx.xml#2374
[angle]: https://github.com/google/angle/blob/b8bf89707a24473f414051bf05af884ea788d2dc/src/libANGLE/renderer/vulkan/vk_renderer.cpp#L5519-L5523
[loader]: https://android.googlesource.com/platform/frameworks/native/+/refs/tags/android-14.0.0_r1/vulkan/libvulkan/driver.cpp#1408
[table]: https://android.googlesource.com/platform/frameworks/native/+/refs/tags/android-14.0.0_r1/vulkan/libvulkan/driver_gen.cpp#681
