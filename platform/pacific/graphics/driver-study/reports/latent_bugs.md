# Latent bugs in Adreno Vulkan 512.384 (4a00b69, vulkan.msm8996.so, build-id 6d49c7cf...) relevant to A530 / A540

Static analysis only. Addresses are virtual addresses in
`work/v384/vulkan.msm8996.so` (vaddr == file offset in the executable segment 0x94000..0x175aa0).
Labels: CONFIRMED-BY-LATER-FIX (a later build adds the missing check), CONFIRMED-CRASH (already observed on the device), SUSPICIOUS
(code shape measured, trigger inferred, no later fix), BENIGN (only reachable through invalid API usage or a path that cannot be NULL).
"Fixed in" lists the first A5x-family build found that changes the code; "never" means still present in 502 21785fdc09 (July 2024).
No patch below has been run; patch bytes were generated and checked by disassembly only.

Shared background (MEASURED):
* Command buffer state in 384: `cmd+0x118` / `cmd+0x120` = arrays of bound descriptor-set pointers (graphics / compute), zeroed at reset
  (0xc1964..0xc1980, memset of `[cmd+0x110]*8` bytes); `cmd+0x128` = L, the pipeline layout of the LAST bind call; `cmd+0x130` = L's set-layout count
  (`[L+0xe0]`); `cmd+0x2e8` / `cmd+0x2f0` = bound graphics / compute pipeline.
* Writers of L: vkCmdBindDescriptorSets 0x9e030/0x9e044, vkCmdPushDescriptorSetKHR 0xa654c/0xa6560, vkCmdPushDescriptorSetWithTemplate 0xa6728/0xa673c,
  reset 0xc1924/0xc198c. Nothing else writes it; vkCmdBindPipeline (0x9d3e8) does not.
* The draw/dispatch flush 0xeea90 (20744 bytes) iterates `for set in 0 .. cmd[0x130]` in nine loops and takes per-set data from L, i.e. it assumes
  "L == layout of the bound pipeline and every set index below L's count is bound". Vulkan does not require either.

| id | label | trigger sequence | who can emit it | evidence (384 addresses) | fixed in | mitigation | confidence |
|---|---|---|---|---|---|---|---|
| LB-1 | CONFIRMED-CRASH | Bind sets with pipeline layout P, later call vkCmdBindDescriptorSets (any set) with another layout Q whose set k has no uniform-buffer binding in some stage, then draw with a pipeline created with P that has UBOs in set k, without re-binding k. Legal when the lower sets of P and Q are compatible. | Dawn/WebGPU (already hit), ANGLE (several pipeline layouts per context), any engine that shares set 0 across layouts | flush UBO loop 0xf0fb8 `ldr x9,[x17,x14]` (table = `*(L+0x2f0+set*8+stage*32)`), 0xf0fc0 `ldr w9,[x9,x22,lsl #2]` with no null test; sibling storage loop tests its table. L stored at 0x9e030. | never (490 0x94cc0, 502a 0x99d58, 502e 0xa70a4 and 0xa7120 identical) | Existing patch, file offset 0xf0fb8, 24 bytes: `296a6ef8260c40b9297976b8c700050bbf00076b62030054` -> `246a6ef8260c40b9640400b4897876b8c700050b66030034` (re-verified against the file by tools/patchgen.py). Better: wrapper re-binds with the bound pipeline's layout before draw when the last layout differs (also covers LB-2..LB-4). | high (observed) |
| LB-2 | SUSPICIOUS (same root cause as LB-1) | As LB-1 but the layout switch comes from vkCmdPushDescriptorSetKHR or vkCmdPushDescriptorSetWithTemplateKHR with a different layout. | Engines that use VK_KHR_push_descriptor (which ones do was not checked; Dawn does not use push descriptors) | 0xa654c `str x20,[x19,#0x128]`, 0xa6560 `str w12,[x19,#0x130]` (push); 0xa6728 / 0xa673c (push with template) | never | same patch / same wrapper rule (treat push-descriptor calls as layout writers) | medium (stores measured, crash path is LB-1's) |
| LB-3 | SUSPICIOUS | Pipeline layout with N set layouts; the application binds only the sets the pipeline statically uses (legal), leaving index i < N never bound in this command buffer; at least one bound set carries descriptor-class flag bits 0x51 or 0x18 in `[set+0xf8]` (bits are OR-ed in by the descriptor write routines 0x106a08 / 0x1070b8; mapping to VkDescriptorType not decoded); draw. The flush then reads through the NULL array entry. Expected signature: SIGSEGV, fault address 0x444 or 0x450, pc = vulkan.msm8996.so+0xf0874, +0xf0980 or +0xf09d8. | ANGLE (from general knowledge of its fixed set-index scheme, not verified here: it binds only the sets a program needs), hand-written OpenXR samples and engines whose layouts contain unused set layouts. Dawn binds every bind group of the layout, so plain WebGPU content should not reach it. | Three loops over `i < cmd[0x130]` without a null test: 0xf0870 `ldr x22,[x8],#8` / 0xf0874 `ldr w0,[x22,#0x444]`; 0xf097c / 0xf0980 `ldr w7,[x27,#0x450]`; 0xf09d4 / 0xf09d8 `ldr w24,[x2,#0x444]`. Sibling loops in the same function DO test: 0xf0770/0xf0774 `cbz x24`, 0xf0be0/0xf0be4 `cbz x9`, 0xf0f5c/0xf0f60, 0xf10d4/0xf10dc. Loop selection: 0xf0838..0xf0858 (`flags & 0x51`, `flags & 0x18`). | never (415 0xf4940/0xf49cc/0xf4a24, 490 0x94594/0x94628/0x94684, 502a 0x995fc/0x99690/0x996ec, 502e unrolled at 0xa62f0..) | Wrapper: when a bind call leaves an index below the layout's set count empty, bind a dummy set allocated from that index's set layout. Or trampoline patch, see "Patch for LB-3" below (3 x 4-byte branch + 64 bytes of code in the zero padding after .plt). | medium: code shape and NULL initialisation measured; that the flag bits are commonly set, and that zero counts are the right skip behaviour, are inferred |
| LB-4 | SUSPICIOUS | L differs from the bound pipeline's layout and the two layouts give a set different slot bases or counts (e.g. bind sets 0..2 with P, bind set 0 with Q which has 1 set, draw with a P pipeline: sets 1..2 are not emitted at all; or Q has more sets than P and stale pointers from earlier binds sit in the higher indices). No NULL dereference: wrong or missing texture/sampler state reaches the GPU, or a set is copied with its own size to an offset computed for another layout. | Same emitters as LB-1 (Dawn, ANGLE). Symptoms would be black/garbage textures, GPU page faults in kgsl (`kgsl ... page fault`), or heap corruption, not a clean SIGSEGV. | Per-stage sizes from L: 0xf0b04 `ldr w1,[x17,#0x1e8]` (x17 = L+stage), 0xf0b70..0xf0b78 `[L+stage*0x1c+0xe4/0xfc/0xf4]`; per-set destination slot from L: 0xf0bf4 `ldr w14,[x22,x24,lsl #2]` (x22 = L+stage*4+0x230); source pointer and LENGTH from the bound set: 0xf0c00 `ldr x1,[x5,#0x110]`, 0xf0c04 `ldr x2,[x5,#0x120]`, 0xf0c10 `bl memcpy`. Loop bound 0xf0bb8 `cmd[0x130]`. | never (same structure in 490/502e flush) | Wrapper rule of LB-1 (keep the driver's L equal to the bound pipeline's layout at every draw). No small binary patch. | medium-low: data flow measured; that the destination buffer can actually be overrun was not proven |
| LB-5 | BENIGN for valid applications | Draw with a pipeline that uses set k while nothing is bound at k (application error), or with no pipeline bound. | none of Dawn / ANGLE (both validate) | 0xf0d6c `ldr x13,[x30,x1,lsl #3]` / 0xf0d78 `ldr x7,[x13,#0xe0]` (set pointer unchecked); 0xeeae8 / 0xeeaf0 (pipeline pointer unchecked) | never | none needed | high |
| LB-6 | BENIGN for valid applications | vkCmdBindDescriptorSets with dynamic offsets where the set's own layout has a dynamic UBO binding but the passed pipeline layout's set-k has no UBO table for that stage (incompatible layout, application error). | none expected | bind helper 0xf4260: 0xf43d4 `ldr x14,[x7,x14]` (x7 = L+0x2f0+set*8) / 0xf43d8 `ldrsw x6,[x14,x20,lsl #2]`, no null test; 0xf4580 / 0xf458c second site | not checked in later builds | none needed | high |
| LB-7 | CONFIRMED-BY-LATER-FIX, application error on 384 | vkUpdateDescriptorSets / vkCmdPushDescriptorSet* / update templates with a buffer descriptor whose buffer is VK_NULL_HANDLE and range is VK_WHOLE_SIZE. | Only code written for VK_EXT_robustness2 nullDescriptor; 384 does not advertise it, so Dawn/ANGLE do not do this | 0x9bf18 `ldr x13,[x9]; cmn x13,#1` then 0x9bf24 `ldp x14,x10,[x9,#-0x10]`, 0x9bf28 `ldr x15,[x14,#0x108]` (NULL buffer dereferenced) | 502a 03dd3ba (`ldur x12,[x9,#-0x10]; cbz x12` at 0x4c348; same in push 0x57140 and templates 0x572e0/0x57354/0x5e6f4/0x5e768) | wrapper may substitute a dummy buffer; no patch generated | high |
| LB-8 | CONFIRMED-BY-LATER-FIX, application error on 384 | vkCmdBindVertexBuffers with a VK_NULL_HANDLE entry; vkCmdFillBuffer / vkCreateBufferView / buffer memory barrier with VK_WHOLE_SIZE on a NULL buffer. | as LB-7 | vkCmdBindVertexBuffers 0x9e0ac `ldr x13,[x3],#8` / 0x9e0b0 `ldr x16,[x13,#0x118]` | 502a (`cbz x22` at 0x4e6a0; vkCmdFillBuffer `cbz x1` at 0x56e34; 0x47d3c; 0x5eafc) | none needed for valid content | high |
| LB-9 | CONFIRMED-BY-LATER-FIX, trigger not decoded | Some image copy / blit / buffer-to-image copy in which a per-image sub-object is absent. | Dawn (texture uploads use vkCmdCopyBufferToImage; copies and blits for mip generation/resolve), ANGLE, compositor paths | 415 -> 415b: helper 0xc8da8 -> 0xc9900 (384 counterpart 0xc5320, 11424 bytes) gains `madd x26,..; cbz x26` (415b 0xcb2a4) and two early-outs; 490 -> 502a: helper 0x5f9c0 -> 0x64328 gains `ldr x3,[x7,#8]; cbz x3` (0x65af4) and `ldr x8,[x20,#8]; cbz x8` (0x65c04) | 415b 994be9a (first), 502a (second) | none without decoding the condition; watch for SIGSEGV inside 384 0xc5320..0xc7fc0 during copies | low (existence of added checks measured; the triggering API state is unknown) |
| LB-10 | SUSPICIOUS (race), trigger not decoded | Concurrent vkQueueSubmit / presentation or command-buffer use from two threads. | Unity/Unreal with threaded rendering; Chromium's GPU process is largely single-threaded per queue, Dawn serialises device access | 490 -> 502a: submit path 0xd2700 -> 0xd8ab8 gains a lock call on `obj+0x98` (502a 0xd9cd0 `bl 0x13a000`) and new null tests; 384 counterpart not resolved by the matcher | 502a | external synchronisation in the wrapper (one mutex around submit/present) is cheap | low |
| LB-11 | CONFIRMED-BY-LATER-FIX, effect not decoded | Re-recording a command buffer (vkResetCommandBuffer / implicit reset in vkBeginCommandBuffer) after it used the two per-command-buffer tables that 502a adds resets for. | any engine that reuses command buffers (all) | 490 0x5bf00 -> 502a 0x60788: added `ldr x9,[x19,#0x260]; cbz x9; str xzr,[x9]; ... stp wzr,w13,[x9,#8]` and the same for `[x19,#0x268]` (0x60aec..0x60b1c). Whether these tables exist in 384 is not determined. | 502a | none known | low |
| LB-12 | BENIGN | Draw-flush helper reads `[x3,#0x70]` where x3 = `cmd+0x190` object. | - | 384 0xf9d58 (`cbz x1` only, then 0xf9d94 `ldr w8,[x3,#0x70]`); callers 0xf0410, 0xf0434. 490 adds `cbz x3` (0x9e470). In 384 the object is used unconditionally at reset (0xc1918 `ldr x0,[x19,#0x190]` ... `bl 0x130b48`), so it is always allocated. | 490 (defensive) | none | medium |
| LB-13 | BENIGN in 384 | vkCreateDescriptorSetLayout with bindingCount 0. | Dawn (empty bind group layouts), ANGLE | 384 0xa2204 `cbz w24` already skips the loop; the `cbz x21` added in 502d (0x52288) guards a loop form that 384 does not have | n/a | none | high |
| LB-14 | NOT DECODED | Image layout computation for particular formats / sample counts. | vkCreateImage, vkCreateFramebuffer, vkBindImageMemory, copies | 415 -> 415b: 0x11c720 -> 0x11f9c0 adds `cmp w21,#0x3f; b.hi` in front of a `udiv` by a value derived from w21 and special cases for internal format ids 0x224/0x227/0x228; 384 counterpart not resolved | 415b | none | low |

## Patch for LB-3 (generated, disassembly-verified, NOT run)

Output of `tools2/patchgen2.py`
(saved as `reports/patch_unbound_set_384.txt`). The cave is the zero padding between the end of
.plt (0x175aa0) and the end of the last executable page (0x176000); those 0x560 file bytes are all zero in the 384 file (checked).
The executable PT_LOAD is offset 0x94000, filesz 0xe1aa0; the loader maps whole pages, so the padding is mapped with the segment, but to be
safe also grow p_filesz/p_memsz of that segment by 0x40 (to 0xe1ae0) when patching the file.

```
loop1  file offset 0xf0874: c04644b9 (ldr w0,[x22,#0x444])  ->  8b140214 (b 0x175aa0)
       file offset 0x175aa0, 24 bytes: 960000b53f801eb83f0000b987ebfd17c04644b971ebfd17
         175aa0 cbnz x22,0x175ab0 ; 175aa4 stur wzr,[x1,#-0x18] ; 175aa8 str wzr,[x1] ; 175aac b 0xf08c8
         175ab0 ldr w0,[x22,#0x444] ; 175ab4 b 0xf0878
loop2  file offset 0xf0980: 675344b9 (ldr w7,[x27,#0x450])  ->  4e140214 (b 0x175ab8)
       file offset 0x175ab8, 20 bytes: 7b0000b57f0100b9b9ebfd17675344b9afebfd17
         175ab8 cbnz x27,0x175ac4 ; 175abc str wzr,[x11] ; 175ac0 b 0xf09a4 ; 175ac4 ldr w7,[x27,#0x450] ; 175ac8 b 0xf0984
loop3  file offset 0xf09d8: 584444b9 (ldr w24,[x2,#0x444])  ->  3d140214 (b 0x175acc)
       file offset 0x175acc, 20 bytes: 620000b51f0000b9ccebfd17584444b9c0ebfd17
         175acc cbnz x2,0x175ad8 ; 175ad0 str wzr,[x0] ; 175ad4 b 0xf0a04 ; 175ad8 ldr w24,[x2,#0x444] ; 175adc b 0xf09dc
```

Behaviour of the patch: a NULL set contributes zero to the per-set count words that the loop would have written
(`[x1,#-0x18]` and `[x1]`, `[x11]`, `[x0]`), then the loop continues with the next set. That mirrors what the checked sibling loops do
(skip the set); whether later code is content with zero counts for an unbound index is INFERRED, not tested.
The wrapper-side dummy-set approach avoids that uncertainty and is preferred.

## Recommended wrapper rule covering LB-1 .. LB-4

Per command buffer and bind point keep: the layout of the bound pipeline, the last layout handed to the driver (bind or push), and which set
indices hold a set (with their dynamic offsets). Immediately before each draw/dispatch (or at vkCmdBindPipeline plus each bind):
1. if the last layout handed to the driver is not the bound pipeline's layout, re-issue vkCmdBindDescriptorSets with the pipeline's layout for the sets
   the application has bound (one call is enough to update L; re-binding all keeps dynamic offsets consistent);
2. for every index below the pipeline layout's set count with nothing bound, bind a dummy set created from that index's set layout.
This needs no knowledge of driver internals and is valid Vulkan, so it is safe on every build in the chain.

## Not examined / not determined

* vkCmdExecuteCommands (0xa5a68): no writer of L inside it and no unchecked table load found by the pattern scan; state inheritance between primary and
  secondary command buffers was not traced further.
* BeginRenderPass / NextSubpass with multiview + MSAA resolve, pipeline creation with missing optional state: the diff chain shows many changes in these
  functions (see diff_chain.md) but no guard-shaped insertion could be tied to a concrete 384 fault; NOT DECODED.
* The pattern scan (`tools2/unchk.py`) only recognises register-indexed table loads followed by a dereference; other shapes are not covered.
* Mapping of the `[set+0xf8]` bits to descriptor types, and the meaning of the dirty-flag constants 0x26/0x66, were not decoded.
