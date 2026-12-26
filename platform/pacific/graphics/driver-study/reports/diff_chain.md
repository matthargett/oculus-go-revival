# Diff chain 415 -> ... -> 502 (A5x-family Adreno Vulkan blobs), plus 384 -> newest

Static analysis only (bytes read with pyelftools/capstone/llvm-objdump; nothing executed or loaded).
Evidence tags: MEASURED = read from the blobs; SITE = vulkan.gpuinfo.org; INFERRED = reasoned from measured facts; NOT DECODED = not determined.

Builds and tags (all A5x-family, all contain A530 + A540 code; see trawl_inventory.md):

| tag | version / build | date | compiler | file |
|---|---|---|---|---|
| 384 | 384 4a00b69 (on device) | 04/09/19 | EV031.26.06.00 | work/v384/vulkan.msm8996.so |
| 415 | 415 7331a27 | 11/13/19 | EV031.27.05.02 | work/v415/vulkan.msm8996.so |
| 415c | 415 b8c7dac | 01/20/21 | EV031.27.05.02 | work/trawl/set_415_b8c7dac_nile/vulkan.sdm660.so |
| 415b | 415 994be9a | 05/28/20 | EV031.27.05.10 | work/trawl/set_415_994be9a_bq8953/vulkan.msm8953.so |
| 490 | 490 e883189 (Pixel 2 Android 11) | 09/02/20 | EV031.31.04.00 | work/trawl/set_p2_490_e883189/vulkan.adreno.so |
| 502a | 502 03dd3ba | 10/28/20 | EV031.32.02.02 | work/trawl/set_502_03dd3ba_mithorium/vulkan.adreno.so |
| 502b | 502 015159c | 04/26/21 | EV031.32.02.09 | work/trawl/set_502_015159c_xsdm660/vulkan.adreno.so |
| 502c | 502 3b5766d | 07/20/21 | EV031.32.02.12 | work/trawl/set_502_3b5766d_fp3/vulkan.adreno.so |
| 502d | 502 a61af92a49 | 05/31/22 | EV031.32.02.17 | work/trawl/set_502_a61af92_asus660/vulkan.adreno.so |
| 502e | 502 21785fdc09 | 07/22/24 | EV031.32.02.17 | work/trawl/set_502_21785fd_nile/vulkan.adreno.so |

Not diffed: 385 bc00834 and 401 436c23c (between 384 and 415; msm8998 builds, held in trawl/themuppets/), the other 415 builds.

## 0. Method and its limits

* Functions from .eh_frame FDEs; matching with the existing tools (match.py + prop.py), change summary with chgsum.py
  (`reports/m_<a>_<b>.json`, `chg_<a>_<b>.txt`).
* New: `tools2/addchk.py` aligns the register-agnostic instruction streams of each matched pair and lists inserted hunks that add
  conditional branches or lock calls (`out2/addchk_<a>_<b>.txt`); `tools2/smallchk.py` filters the short "guard-shaped" insertions;
  `tools2/whoreach.py` / `chkidx.py` list the exported vk* entry points whose static call graph reaches a function;
  `tools2/back.py` maps a function of a later build back along the chain to its 384 address.
* Reachability is a LOWER bound: the driver dispatches most command-buffer work through vtables, which the static call graph does not follow
  (e.g. many render-pass functions show only "vkEndCommandBuffer").
  * CORRECTION (recheck round, see reports/recheck.md R7): for the 384 draw/dispatch flush and the descriptor bind helper the indirect calls have now been resolved with Ghidra's reference manager; the entry-point lists given for LB-1, LB-2 and LB-4 are complete, not a lower bound. Other rows keep the lower-bound caveat.
* Three steps are "clean" (same compiler family, most functions byte-identical): 415->415b, 490->502a->502b->502c. Three are "noisy"
  (almost every function re-generated): 415b->490 (compiler 27 -> 31, object layouts shifted), 502c->502d, 502d->502e. On noisy steps only
  guard-shaped insertions in functions with >= 0.8 stream similarity were looked at; everything else there is NOT DECODED.
* What was decoded by hand is stated per item. The lists are therefore a sample of the fixes, not a complete changelog.

Match statistics (MEASURED):

| step | identical fns | changed fns | old-only | new-only | net call-site delta in changed fns (fwrite / mutex) |
|---|---|---|---|---|---|
| 415 -> 415c | 1204 | 2 (version string only) | 0 | 0 | 0 / 0 |
| 415 -> 415b | 960 | 242 (+8.9 KB) | 4 | 11 | 0 / 0 |
| 415b -> 490 | 257 | 883 | 73 | 187 | -321 / +13 |
| 490 -> 502a | 918 | 389 (+5.3 KB) | 20 | 45 | +11 / +2 |
| 502a -> 502b | 1328 | 20 | 4 | 116 (small helpers) | 0 / 0 |
| 502b -> 502c | 1250 | 95 | 119 | 2 | 0 / 0 |
| 502c -> 502d | 340 | 894 | 113 | 209 | -15 / +19 |
| 502d -> 502e | 458 | 893 (+101 KB) | 92 | 121 | +15 / -22 |
| 384 -> 502e | 131 | 842 | 238 | 499 | -99 / +14 |

415c (the January 2021 "415" in sony nile lineage-22.2) is the same code as 415 7331a27: only the version-string function differs. It adds nothing.

## 2b. Is the stale-layout table lookup in the draw-time flush fixed later? NO (MEASURED)

The crash: the UBO loop of the draw-time flush reads `tbl = *(L + base + set*8 + stage*32)` and then `tbl[binding]` with no null test,
where L is the pipeline layout of the LAST vkCmdBindDescriptorSets / vkCmdPushDescriptorSet call, not the layout of the bound pipeline.
The table is allocated lazily by the layout builder only for sets that have uniform-buffer bindings in that stage.

Side by side (same statement in every build; only registers and struct offsets move):

```
384  flush 0xeea90                 490  flush 0x92990                 502a flush 0x97a08                 502e flush 0xa3ae0
f0fb8 ldr x9,[x17,x14]             94cc0 ldr x12,[x25,x1]             99d58 ldr x12,[x25,x1]             a70a4 ldr x3,[x17,x15]
f0fbc ldr w6,[x1,#0xc]             94cc4 ldr w7,[x24,#0x10]           99d5c ldr w11,[x16,#0x10]          a70a8 ldr w17,[x24,#0x10]
f0fc0 ldr w9,[x9,x22,lsl #2]  <--  94cc8 ldr w12,[x12,x26,lsl #2] <-- 99d60 ldr w12,[x12,x23,lsl #2] <-- a70ac ldr w12,[x3,x4,lsl #2] <--
f0fc4 add w7,w6,w5                 94ccc add w3,w7,w5                                                    a70b0 add w7,w17,w2
f0fc8 cmp w5,w7                    94cd0 cmp w5,w3                                                       a70b4 cmp w2,w7
f0fcc b.hs f1038                   94cd4 b.hs 94c94                                                      a70b8 b.hs a7020
(415: f4ffc..f5010, same shape)                                                                          (second, unrolled copy at a7120..a7128)
```

No `cbz` on the table pointer in any of them. The sibling storage-buffer loop DOES test its table in every build
(490 0x94e00 `ldr x23,[x11,x9,lsl #3]; cbz x23`; 502e 0xa7740 `ldr x24,[x9,x5,lsl #3]; cbz x24`), so the asymmetry is unchanged.

The source of L is unchanged as well (vkCmdBindDescriptorSets stores unconditionally):

```
384  0x9e030 str x2,[x0,#0x128] ; 0x9e034 ldr w9,[x2,#0xe0] ; 0x9e044 str w9,[x0,#0x130]
490  0x4b57c str x2,[x0,#0x148] ; 0x4b580 ldr w9,[x2,#0xe0] ; 0x4b58c str w9,[x0,#0x150]
502e 0x50f34 str x2,[x0,#0x1b0] ; 0x50f38 ldr w9,[x2,#0xe0] ; 0x50f4c str w9,[x0,#0x1b8]
```

and the 502e flush still loads L from the command buffer (0xa61b4 `ldr x28,[x19,#0x1b0]`), table base `add x13,x22,#0x300` (0xa667c).

The lazy allocation in the layout builder is unchanged through 502c (MEASURED: builder matched 384 0x1138d8 -> 415 0x1193b8 -> 415b 0x11c658 ->
490 0xb9070 -> 502a 0xbdef0 -> 502b 0xbd7d8 -> 502c 0xbc458, 3732/3756 bytes; the `ldur x4,[x22,#-0x20]; cbnz` skip-if-already-allocated
sequence is at 384 0x113ab8, 490 0xb95e0, 502c 0xbc9c8). In 502d/502e the builder was re-generated and was not re-located (NOT DECODED),
but the consumer is still unchecked there, so the bug is at best unchanged.

Consequences:
* There is no "their approach" to back-port. Every A5x-family build found, up to the July 2024 one, needs the same mitigation.
* The existing 24-byte patch for 384 (file offset 0xf0fb8, `296a6ef8260c40b9297976b8c700050bbf00076b62030054` ->
  `246a6ef8260c40b9640400b4897876b8c700050b66030034`) stays valid for 384 only. For 490 the equivalent site is 0x94cc0, for 502a 0x99d58,
  for 502e 0xa70a4 AND 0xa7120 (two copies); patch bytes for those were not generated.
* The same root cause has further symptoms (latent_bugs.md, LB-2 .. LB-4). A wrapper-side fix (re-issue vkCmdBindDescriptorSets with the bound
  pipeline's layout before a draw whenever the last layout passed to the driver differs from the bound pipeline's layout, and make sure every set
  index below that layout's set count holds a set) addresses all of them; the cbz patch addresses only the null-table symptom.

## Step 415 -> 415b (994be9a, May 2020). Clean step.

(a) Robustness / behaviour changes found (addresses 415 -> 415b; 384 counterpart where the chain resolves):

| # | 415 -> 415b (384) | change (MEASURED) | reached from | reading |
|---|---|---|---|---|
| 1 | cf310 -> d0b80 (384 ccd70) | two added blocks: `if (p=[x19+0x200]) { free(p); [x19+0x200]=0 }`, same for +0x208 | not on static graph (destructor) | leak fix on object teardown; no crash relevance |
| 2 | c8da8 -> c9900 (384 c5320) | +556 bytes, 12 hunks incl. `madd x26,..; cbz x26` before a load at cb2b0 and two new early-outs | vkCmdCopyImage, vkCmdBlitImage, vkCmdCopyBufferToImage | copy/blit path hardening; exact condition NOT DECODED |
| 3 | a7238 -> a76b8 vkCmdCopyImage (384 a4d90) | new pre-pass over regions (`cbnz w13 -> skip`, per-region loop with `cbz x11`, `cbz x8`) | vkCmdCopyImage | added validation/fast path before the generic copy; NOT DECODED further |
| 4 | 126dc8 -> 129ea8 (384 121d50) | `cmp w2,#5` now followed by `b.hi` before `lsl w7,w9,w2` (shift by memory-type index > 5 no longer evaluated) | BeginRenderPass, NextSubpass, Copy/Blit/Resolve, ClearAttachments | bounds guard on a 3-bit type field; benign in 384 (shift result was masked) |
| 5 | f2780 -> f56a8 draw flush (384 eea90) | one added `tbnz` on a stack flag at f83bc | vkCmdDraw*, vkCmdDispatch | skips a state block when flag set; NOT DECODED |
| 6 | 11c720 -> 11f9c0, 11ebe8 -> 121e68, 1237f8 -> 126a80 | image-layout code: new special cases for formats 0x224/0x227/0x228 and a `udiv`-by-zero guard (`cmp w21,#0x3f; b.hi`) | vkCreateImage, vkCreateFramebuffer, vkBindImageMemory, copies | format-specific fixes (VkFormat 548/551/552 are not core formats; likely internal ids). NOT DECODED |
| 7 | a9c00 -> aa088 vkCreateFramebuffer (+732), 1070b8 -> 10a0f0 (+604), fcc08 -> ffb28 (+268) | many hunks | vkCreateFramebuffer, BeginRenderPass, NextSubpass, ClearAttachments | render-pass set-up changes; NOT DECODED |
| 8 | b1b30 -> b2400 vkWaitForFences (+388), a5eb0 -> a62b0 vkBindImageMemory2 (+128) | restructured | those entry points | NOT DECODED |
| 9 | 96a48/af4c8/b2338 vkGetPhysicalDeviceQueueFamilyProperties(2) 80 -> 756 / 92 -> 392 | helper inlined | - | no behaviour reading |

(b) see 2b: unchanged. (c) extension name table identical to 415 (56 entries). (d) strings: only the compiler version changed (27.05.02 -> 27.05.10).
(e) nothing decoded as performance work. (f) no fwrite/mutex call-site changes; libgsl of this set adds the KGSL sparse ioctls 0x50..0x55.

## Step 415b -> 490 (Pixel 2 Android 11). Noisy step.

Compiler 27 -> 31, command-buffer and device struct offsets shift (bound-layout pointer cmd+0x128 -> cmd+0x148), 883 of 1213 functions differ.

(a) Guard-shaped insertions in well-matched functions (490 address; 384 counterpart):

| # | 490 fn (384) | change (MEASURED) | reading |
|---|---|---|---|
| 1 | 9e458 (384 f9d58), called twice from the draw flush (384 0xf0410, 0xf0434) | entry now `cbz x0; cbz x3` before `ldrsh w8,[x0,#0x180]` / `ldr w14,[x3,#0x78]`; 384 tests only x0 and x1 and then reads `[x3,#0x70]` | x3 is cmd+0x190 in 384 (cmd+0x1b0 in 490), a command-buffer state object. 384 dereferences it unchecked when device flag word +0x180 has bit 15 set. Meaning of that flag NOT DECODED. In 384 that object is always allocated (latent_bugs.md LB-12, benign) |
| 2 | 977b0/976f0 (384 f3c50/f3b98), 9b360 (384 f6e48), a17c8 | `ldr x,[obj+0x108]->[+8]; cbnz` else call 0xd69f0 and reload | new lazy GPU-address assignment for memory objects (feature); the 384 code has no lazy state, so no 384 bug |
| 3 | d20e0 (384 12d218) | three `cbz x22` guards | GPU-scope profiler output path only (strings "GPU SCOPE: Disabled"); irrelevant unless profiling is on |
| 4 | d19f0 (384 12cd18) | `ldr x0,[x20,#0x100]; cbnz` else create | lazy creation; feature |
| 5 | f1650 (384 14e1e0) | `cbz x9` before `add x15,x9,x10; str` | null result of an allocation no longer offset and stored; error-path hardening |

(c) extension name table 56 -> 78: adds VK_EXT_depth_range_unrestricted, device_memory_report, filter_cubic, fragment_density_map2, host_query_reset,
index_type_uint8, line_rasterization, pipeline_creation_cache_control, provoking_vertex, separate_stencil_usage, subgroup_size_control,
texture_compression_astc_hdr, vertex_attribute_divisor, VK_KHR_buffer_device_address, imageless_framebuffer, separate_depth_stencil_layouts,
shader_subgroup_extended_types, timeline_semaphore, uniform_buffer_standard_layout, wayland_surface, VK_QCOM_render_pass_external_format,
render_pass_shader_resolve, render_pass_store_ops, render_pass_transform; removes VK_EXT_buffer_device_address, VK_KHR_pointer_cast_to_pointer.
New exports: vkCreateRenderPass2 / vkCmdBeginRenderPass2 / NextSubpass2 / EndRenderPass2 (core names), vkCmdDrawIndirectCount,
vkCmdDrawIndexedIndirectCount, vkResetQueryPoolEXT, vkCmdSetLineStippleEXT, vkGetBufferDeviceAddress(KHR), vkGetBufferOpaqueCaptureAddress.
The name table is NOT what is advertised: see section "Extensions actually advertised".

(d) strings added: "ApplyApplicationProfile", "libadreno_app_profiles.so", "Updatable game driver", "Preinstalled game or prerelease driver",
"ro.gfx.driver.0", "ro.gfx.driver.1", "ro.build.version.sdk", "Compute/Graphics pipeline created without a pipeline cache.",
"Initializing Fragment Density State", "Reading Fragment Density Map", "Could not allocate shadow fragment density map, subsequent reads will be slow",
"Msaa Resolve", "Occlusion Query Only Subpass", "iResolve Attachment Index", "iResolveFillColor0..3", "GpuScopeGetVersion".
Removed: "%s: Buffer is not an ION buffer", "Could not determine a valid bin configuration, falling back to less optimal path".
No application or engine name (Chrome, ANGLE, Dawn, Unity, Unreal, Oculus) appears in ANY of the Vulkan blobs (384 .. 502e). From 490 on,
per-application behaviour is delegated to an optional library `libadreno_app_profiles.so` (symbol ApplyApplicationProfile); that library is not
in any of the vendor trees examined, so its content is NOT DETERMINED. INFERRED: without it no profile is applied.

(e) performance-relevant (string level only; code NOT DECODED): shader-resolve render passes (VK_QCOM_render_pass_shader_resolve),
store-op NONE (VK_QCOM_render_pass_store_ops), FDM "shadow" copy for fast reads, FDM2.

(f) risks: 321 fewer fwrite call sites than 415b in matched functions, i.e. the per-call trace/log sites that 415 had in command paths
are largely gone (lower hot-path cost than 415); +13 mutex call sites. New hard requirements: packed relocations (APS2 + RELR, fine on Android 9+),
matching libgsl (gsl_ion_heap_id_mask), GLES interop: GL_EXT_semaphore still missing in the GLES blob (gone since 415).

## Step 490 -> 502a (03dd3ba, Oct 2020). Clean step; the most informative one.

(a) Robustness changes (490 -> 502a address; 384 counterpart where relevant):

| # | function | change (MEASURED) | reached from | reading |
|---|---|---|---|---|
| 1 | vkUpdateDescriptorSets 49270 -> 4c228 (384 0x9be40) | new `ldur x12,[x9,#-0x10]; cbz x12` before the VK_WHOLE_SIZE fix-up of a buffer descriptor | vkUpdateDescriptorSets | buffer == VK_NULL_HANDLE with range == VK_WHOLE_SIZE no longer dereferences NULL. 384 0x9bf24..0x9bf2c does `ldp x14,x10,[x9,#-0x10]; ldr x15,[x14,#0x108]` unchecked |
| 2 | vkCmdPushDescriptorSetKHR 53b10 -> 57010, vkCmdPushDescriptorSetWithTemplate 53ce0 -> 571e8, vkUpdateDescriptorSetWithTemplate 5a0a0 -> 5e618 | same null-buffer test in each (2 sites in the template variants) | those entry points | same as 1 |
| 3 | vkCmdBindVertexBuffers 4b618 -> 4e628 (384 0x9e090) | `cbz x22` on each pBuffers[i] | vkCmdBindVertexBuffers | NULL vertex buffer handle accepted. 384 0x9e0ac..0x9e0b0 reads `[buffer,#0x118]` unchecked |
| 4 | vkCmdFillBuffer 53940 -> 56e30 (384 0xa6210), vkCreateBufferView 44d38 -> 47ca0, 5a4d0 -> 5ea60 (buffer barrier with VK_WHOLE_SIZE) | `cbz` on the buffer pointer | those entry points | NULL-handle tolerance |
| 5 | 5f9c0 -> 64328 | two `ldr x,[x,#8]; cbz` tests and a `cmp; b.ls` range test | vkCmdCopyImage, vkCmdBlitImage, vkCmdCopyBufferToImage | copy/blit helper tolerates a missing sub-object; condition NOT DECODED |
| 6 | 6bd88 -> 74f08 | `ldr x8,[x0,#0xf0]; cbz x8 -> return` at entry | vkCreateFramebuffer | early-out on missing object |
| 7 | a1338 -> a61d8 | entry guard `cbz x1; cmp w4,#2; b.ne -> return` | vkEndCommandBuffer (vtable) | early-out; NOT DECODED |
| 8 | vkQueueSubmit path d2700 -> d8ab8 | `cbz x14` around an added lock call (`bl 0x13a000` on object+0x98) and new `cbz x24` | vkQueueSubmit | added locking of a per-queue object during submit; race fix (INFERRED) |
| 9 | vkBeginCommandBuffer 49ce8 -> 4cca8 and d3f88 -> da358 | new block writing a flag to `[x14,#0x22c]` when `[dev->0x220]->0x68 | 4 == 5` | vkBeginCommandBuffer, BeginRenderPass | new state, NOT DECODED |
| 10 | 5bf00 -> 60788 (command buffer reset) | clears two more per-command-buffer tables (`[x19,#0x260]`, `[x19,#0x268]`) with null tests | vkBeginCommandBuffer, vkResetCommandBuffer | more state reset on reuse (stale state across re-recording) |

Items 1-4 go together with the new VK_EXT_robustness2 name in the 502a table (nullDescriptor semantics). They are application errors on 384
(which has no robustness2), so they only matter if an engine passes VK_NULL_HANDLE buffers.

Feature work in the same step (MEASURED): vkCmdBeginRenderPass / 2 grew 312 -> 836 bytes and now parses the pNext chain for
sType 1000108003 (VkRenderPassAttachmentBeginInfo, imageless framebuffer) and 1000282001 (VkRenderPassTransformBeginInfoQCOM) with a calloc'd
attachment array; vkCreateFramebuffer 788 -> 4568 bytes; the framebuffer analysis function 6bf38 -> 75090 shrank by 5468 bytes and LOST the strings
"Disabling fragment density map due to incompatible blt" and "... due to not all binning" (FDM is no longer switched off in those two cases);
new strings "BinFragmentDensityData", "aoBinFragmentDensityData" (per-bin density data).

(c) name table 78 -> 80: + VK_EXT_private_data, VK_EXT_robustness2. Exports + vkSetPrivateDataEXT/GetPrivateDataEXT, vkResetQueryPool (core name).
(d) see above. (e) FDM with per-bin data; binning no longer a reason to disable FDM. (f) +11 fwrite, +2 mutex call sites; new imports
gsl_device_getname (libgsl) and validate_resource_memory_layout_metadata (libadreno_utils): the matching 502 libgsl/libadreno_utils are mandatory.

## Step 502a -> 502b (015159c, Apr 2021). Clean, 20 functions.

* 8b2c0 -> 8ab50, dc0c8 -> ddab8, vkGetAndroidHardwareBufferPropertiesANDROID 5a7a0 -> 597a0, 7a0d0 -> 796c0: AHardwareBuffer handling now queries the
  QTI gralloc mapper over HIDL (new DT_NEEDED vendor.qti.hardware.display.mapper@2.0/@3.0, mapperextensions@1.1, libhidlbase, libutils).
  This is a load-time requirement: without those libraries in /vendor the blob does not dlopen.
* 75090 -> 74118 (framebuffer/FDM analysis) +1384 bytes, +47 conditional branches: NOT DECODED.
* 91448 -> 90d28 (NextSubpass path): one added `tbnz w9,#4` skip.
* 116 new small calloc/free helper functions. No string changes besides compiler version and the mapper library names.

## Step 502b -> 502c (3b5766d, Jul 2021, Fairphone 3). Clean, 95 functions.

* The mapper dependency is gone again (this is an msm8953 build without it): DT_NEEDED equals 384's list.
* + VK_KHR_shared_presentable_image in the name table (81).
* f9ed8 -> f6aa0 (copy/blit helper, 8 hunks), c3ef8 -> c2b78 (image layout, +168), vkGetAndroidHardwareBufferPropertiesANDROID (4 hunks),
  new function 0xc6900 (4436 bytes): NOT DECODED.

## Steps 502c -> 502d (a61af92a49, May 2022) and 502d -> 502e (21785fdc09, Jul 2024). Noisy.

Nearly all functions re-generated (894 and 893 changed), so only guard-shaped insertions were looked at.

502c -> 502d (502d address; 384 counterpart):
* vkCreateDescriptorSetLayout 508a0 -> 52178 (384 0xa2190): added `cbz x21` on a pointer taken from the create info before the binding loop.
* vkAcquireImageANDROID 51800 -> 530b8 (384 0xa3470): added `cbz x21`.
* d9b20 -> dcdb0 (384 0x131640; called from vkCreateFramebuffer and the command-buffer reset): two added `cbz x21`.
* c5d00 -> c5a28: `cbnz x8` else call 0xde980 (lazy creation) and a `cbz x8`.
* about 15 functions of the form `ldr x0,[obj,#N]; cbnz x0` else `ldr x0,[obj,#0x2b0]` with a small integer id: cached per-id objects now fall back to a default
  when absent (feature refactor).
* vkCreateDevice: several added null tests on `[x21,#0x220]`.
* name table + VK_EXT_external_memory_dma_buf; mapper DT_NEEDED back; libgsl gains DT_NEEDED libion.so; +19 mutex call sites.

502d -> 502e:
* vkWaitForFences 5ec40 -> 6c3a0: four added `cbnz x22` tests (fence object may be absent).
* vkEndCommandBuffer 4d080 -> 4f970: new block guarded by `cbz x23` / `cbz x22` (new feature state).
* 8e0b0 -> 98a90 (384 0xe88e0, index-buffer state) and 4d888 -> 50110: `ldr x,[buf,#0x130]; cbnz` tests on the buffer's memory object. 384 already
  tests the corresponding field (`ldr x12,[x8,#0x118]; cbz x12` at 0xe8934), so this is not a 384 bug.
* df070 -> f23b0, e82b8 -> fcc30: null tests before optional frees.
* +101 KB of code, -22 mutex call sites, +15 fwrite; imports + __system_property_get, getauxval, "ro.arch" string. NOT DECODED beyond this.

## 384 -> 502e directly

Only 131 functions are byte-identical and the stream similarity of most pairs is low (compiler 26 -> 32), so the direct diff adds little beyond the
stepwise chain. The guard-shaped hits at >= 0.7 similarity are the lazy GPU-address ones already listed under 415b -> 490 and vkCmdFillBuffer (NULL buffer).
File: `reports/small_384_502e.txt`.

## (c) Extensions actually advertised on A530 and A540 per build

The blob's name table (52 / 56 / 78 / 80-82 entries) is a superset; a per-chip gate function clears entries for the A5x class
(384: 0xe51d8, gate compare at 0xe561c; 490: 0x8b268, compare 0x8b4c4; 502e: 0x98260, compare 0x984b8; A540 takes a separate branch that sets mode 4,
other A5x chips go through the `id-0x4001f8` jump table). The per-field decode of that gate was done earlier for 384/415 only
(`reports/ext_gating.txt`); for 490/502 it is NOT DECODED. What real devices report (SITE,
`reports/ext_matrix_gpuinfo.txt`, 15 reports):

| build | A530 device exts | A540 device exts | differences that matter |
|---|---|---|---|
| 384 (Pixel XL) | 32 | (385 Pixel 2 not tabulated) | baseline |
| 393 (Oculus Go stock, Android 7.1, apiVersion 1.0.87) | 26 | - | no AHardwareBuffer, driver_properties, incremental_present, display_timing, global_priority, shared_presentable_image |
| 415 | 33 | 34 | A540 adds VK_EXT_fragment_density_map; A530 never advertises FDM in any build |
| 454 | 34 | - | + line_rasterization, pipeline_creation_feedback |
| 472 | 35 | - | + index_type_uint8 |
| 490 | 35 (Mi 5) | 42 (Pixel 2) | Pixel 2 adds device_memory_report, pipeline_creation_cache_control, astc_hdr, separate_depth_stencil_layouts, QCOM render_pass_shader_resolve, render_pass_store_ops, FDM |
| 502 | 41 | 42-43 | A530 gets the six 490/Pixel-2 additions; FDM stays A540-only |
| 529 / 555 (Quest 1) | - | 44 | + VK_EXT_fragment_density_map2, VK_EXT_private_data |

Never advertised on any A5xx report, although present in the name tables: VK_KHR_imageless_framebuffer, VK_KHR_timeline_semaphore,
VK_KHR_buffer_device_address, VK_EXT_descriptor_indexing, VK_KHR_spirv_1_4, VK_KHR_shader_float16_int8, VK_EXT_scalar_block_layout,
VK_EXT_host_query_reset, VK_KHR_uniform_buffer_standard_layout, VK_EXT_robustness2, VK_EXT_transform_feedback, VK_KHR_image_format_list,
VK_EXT_subgroup_size_control, VK_QCOM_render_pass_transform. Whether a qgl_config.txt override can switch them on in 490/502 is NOT DECODED;
all builds still read `qgl_config.txt` from /data/vendor/gpu/, /data/misc/gpu/ and /data/local/tmp/vulkan/ (strings present in 384, 490, 502a, 502e),
so the mechanism described for 384/415 exists, but forcing an extension the A5x class was never validated for is a new source of crashes, not a fix.
FDM on A530: gated off by chip id in every build (384 gate: only id 0x40021c keeps it). Forcing it on the Go is unvalidated.

[CORRECTION (recheck round, R4): decoded. In 490 and 502c the settings file and the properties are applied after the A5x chip routine and have a writer for every extension support word, so a qgl_config.txt line can switch these back on.]

[CORRECTION (recheck round, R5): the settings file is read from two directories only, /data/vendor/gpu/ and /data/misc/gpu/. /data/local/tmp/vulkan/ is the directory of the optional profiler layer library (libVKLayer_q3dtools.so, loaded when debug.vulkan.profiler is set), not a qgl_config.txt location. The property prefix is `ro.vendor.qcom.adreno.qgl.`.]

## (e) Performance-relevant changes actually decoded

Decoded to code level: none beyond the structural facts above (FDM no longer disabled for "incompatible blt"/"not all binning" in 502a;
BeginRenderPass pNext parsing; trace fwrite sites removed in 490; lock added in submit path in 502a). LRZ, render-mode (binning vs direct) heuristics,
tile load/store, multiview, MSAA resolve, pipeline cache and descriptor update paths changed in the noisy steps but were NOT DECODED;
no claim is made about their direction.

[CORRECTION (recheck round, R7): the "lock added in submit path" (490 0xd2700 -> 502) is in the worker of the GPU SCOPE profiling log (it drains a queue to a log file and atrace), not in vkQueueSubmit. It matters only when that logging is enabled.]

## (f) Regression / risk summary for a 4.4-kernel A530 target

| risk | 415 | 490 | 502a / 502c | 502b / 502d / 502e |
|---|---|---|---|---|
| loads with 384-style vendor libs (DT_NEEDED) | yes | yes | yes | NO: needs QTI display mapper HIDL libs + libion |
| needs matching libgsl + libadreno_utils + libllvm-glnext | recommended | required | required | required |
| KGSL ioctls beyond 384's set | none | sparse 0x50..0x55 present in libgsl (use not established -- CORRECTED below the table) | same | same |
| GLES GL_EXT_semaphore(_fd) | dropped | dropped | dropped | dropped |
| trace fwrite sites in command paths | many (added in 415) | mostly removed | +11 | similar |
| field evidence on A530 (SITE) | 15 reports | LG G5, Mi 5 | Mi 5 (Android 11-13), ZUK Z2 Plus | none specific to these three builds |
| known stale-layout crash | present | present | present | present |
| unbound-set NULL dereference in flush (latent_bugs.md LB-3 -- CORRECTED below the table) | present (0xf4940, 0xf49cc, 0xf4a24) | present (0x94594, 0x94628, 0x94684) | present in 502a (0x995fc, 0x99690, 0x996ec); 502c not re-checked | present in 502e (0xa62f0.., unrolled); 502b/502d not re-checked |

[CORRECTION (recheck round, R1): use established. The sparse calls are reached only from vkCreateBuffer/vkCreateImage with a sparse create flag, from two extra memory types that exist only when the sparseBinding setting is 1, and from vkQueueBindSparse; the feature settings default to 0 in 384, 490 and 502c.]

[CORRECTION (recheck round, R2): these three loops run only when the setting HwBindlessMode equals 9. Default is 0 in 384 and the A5x chip routine forces 0 in 384 and 490, so the loops are not executed on Adreno 530/540 in the default configuration. LB-3 is withdrawn as a default-configuration bug.]

Kernel-side requirements that static analysis of user space cannot settle: KGSL_PROP_* queries, UBWC/format support, secure-memory and
ION heap ids used by the 502 libgsl (`gsl_ion_heap_id_mask`). These need a boot test.
