# R9: driver 512.555 from OnePlus 5 OxygenOS 10.0.1 -- BLOCKED (the official package holds 415), plus R10

Static analysis only; nothing from any blob was executed or loaded. Tags: MEASURED, INFERRED, UNDECODED.
Tools for R9: curl with a generic client, unzip, own block-image unpacker (`tools4/sdat.py`), debugfs (read-only dump from the ext4 image), sha256sum, strings.

## R9.1 Obtaining the driver set -- BLOCKED

### What the official package contains -- MEASURED

- Source: OnePlus's own OTA file server, `https://otafsg.h2os.com/patch/amazone2/GLO/OnePlus5Oxygen/OnePlus5Oxygen_23.J.69_GLO_069_2010292138/OnePlus5Oxygen_23_OTA_069_all_2010292138_6700.zip`
  (HTTP 200, 1,942,256,383 bytes, ETag a7ca1b00fcfd520f2154d7ceac64d69f-371). Package SHA-256: `660db8238cde8734ff6b4b05a0f92f9a7986952b640363e257c6875cb3002954`.
- Package metadata: ota_version `OnePlus5Oxygen_23.J.69_GLO_069_2010292138`, post-build `OnePlus/OnePlus5/OnePlus5:10/QKQ1.191014.012/2010292059:user/release-keys`, security patch 2020-09-01, vendor build date Thu Oct 29 21:14:05 CST 2020. This is the OxygenOS 10.0.1 release of November 2020, the last OnePlus 5 package that any public page indexes.
- `/vendor/lib64/hw/vulkan.msm8998.so` in it: 1,469,880 bytes, sha256 `904ce44cd954fa20847d989317ff2163867ab7bc391360a82c468dd7b91ffc6e`, git blob d762a25f, version string `V@415.0 (GIT@6209c5d, Ifdcc64d6e8, 1576143393) (Date:12/12/19)`, compiler EV031.27.05.03.
  That is byte-identical to the TheMuppets oneplus/xiaomi/razer msm8998 blob and to the `415.0 | 6209c5d | 12/12/19` row already in `work/out/trawl_inventory.md`.
- So the official OxygenOS 10.0.1 package does NOT carry 512.555. Nothing new was gained from it.
- Kept (driver files and SOURCE.tsv only; the archive and the vendor image are deleted): `work/trawl/set_oos1001_op5_069_is415/`.

### Why report 47699 does not match -- MEASURED facts, INFERRED explanation

- MEASURED. Report 47699 gives android.BuildVersionIncremental 2012030314 (3 Dec 2020). The package above is build 2010292059. So the reporting phone ran a later build than the one that is publicly indexed.
- MEASURED. No official index for that later build could be reached: OnePlus's update-check API (`otag.h2os.com/post/Query_Update`) answers HTTP 204 with an empty body to every query (tried from OTA_069, OTA_067 and an old 2017 build); the file server refuses directory listings; `otafsg1.h2os.com` answers 403 for the same path that works on `otafsg.h2os.com`; `oxygenos.oneplus.net` and `storeapi-na.oneplus.com` do not connect; the oneplus.com software-upgrade page now only shows a notice that it has been retired. Web searches for the build number, for OTA_070/071 file names and for HydrogenOS equivalents returned nothing.
- MEASURED. Report 47699 was submitted on 2026-04-08. It is identical to the Quest report 12292 (512.555.0, engineering build of April 2021) in every field the parser extracts: 44 device extensions with the same revisions, the same core properties, the same core 1.0 features.
- INFERRED. The most likely explanation is a OnePlus 5 on (rooted) stock firmware with a user-installed 555 driver taken from the Quest, not a driver that OnePlus shipped: a hotfix five weeks after a release that still carried a December-2019 driver would be an unusual place to change the GPU driver, and the only two 555 reports in the listing are this phone and a Quest engineering build. This cannot be settled without the 2012030314 package.

### Candidate sources NOT used (for the owner to decide)

- OnePlus 5T, official server, not downloaded: `https://otafsg.h2os.com/patch/amazone2/GLO/OnePlus5TOxygen/OnePlus5TOxygen_43.J.69_GLO_069_2010292144/OnePlus5TOxygen_43_OTA_069_all_2010292144_de4a6fa.zip` (HTTP 200, 1,954,032,484 bytes). Same October 2020 build generation; the shared msm8998 vendor tree already matches the 415 blob, so 555 is not expected in it.
- Third-party mirrors, not downloaded: androidfilehost.com folders `?flid=326709` and `?flid=320103` (they list the same OTA_069 file; none lists a 2012030314 file).
- Quest 1 firmware is where 529 and 555 certainly exist (reports 11350 and 12292). No official download location for Quest firmware is known to me and none was searched for among unofficial archives.

## R9.2 and R9.3 -- NOT DONE (no 555 blob)

Identification, the Adreno 530 path, LB-1/LB-2/LB-4 status, KGSL ioctl words, the extension table / A5x chip routine, the added-check diffs against 502c/502e and the GLES check all need the 555 binaries. None of them can be answered from what is held. In particular the most important question, whether the stale-layout draw fault LB-1 is fixed in 555, stays open; what is known is unchanged from the chain: LB-1 is present in every build held, up to 502 21785fd (July 2024).

## R9.4 Who reported 454, 472, 502, 529 and 555 (vulkan.gpuinfo.org listings for Adreno 530 and Adreno 540) -- MEASURED

Listing rows are from the saved listings (170 rows for Adreno 530, 171 for Adreno 540); build fields are from each report page. "custom" means the incremental is an `eng.<user>.<date>` string or a bare epoch/hash, the pattern of community ROM builds; such a phone's blob comes from somebody else's vendor tree, not from its own official firmware.

| report | device (model) | GPU | driver | Android | BuildID | incremental | kind |
|---|---|---|---|---|---|---|---|
| 9251 | Sony Xperia XZ1 (G8342) | 540 | 454 | 9 | 47.2.A.11.228 | 3311891731 | official Sony firmware |
| 8977 | Google Pixel 2 | 540 | 454 | 11 | RPB1.200504.020 | 6557529 | official Google build (Android 11 beta) |
| 15188 | LG V30 (LG-H932) | 540 | 454 | 12 | SP2A.220405.004 | eng.lllgts.20220502.123540 | custom |
| 37197 | LeEco Le Max 2 (LEX820) | 530 | 454 | 13 | TQ3C.240705.001.C2 | eng.cbg-x2.20240720.135129 | custom |
| 14312 | Xiaomi Mi 5 | 530 | 454 | 9 | PPR2.180905.006.A1 | eng.root.20180915.103453 | custom |
| 13964 | Xiaomi Mi 5 | 530 | 454 | 8.1 | OPM5.171019.017 | eng.mathee.20180401.104524 | custom |
| 8544 | LG V20 (LG-H990) | 530 | 454 | 10 | QQ2A.200405.005 | eng.etmsys.20200412.021603 | custom |
| 8483 | LG G5 (LG-H850) | 530 | 454 | 9 | PQ3A.190801.002 | eng.casper.20200424.025119 | custom |
| 16871 | Xiaomi Mi 5 | 530 | 472 | 10 | QQ3A.200805.001 | eng.andrze.20201119.201659 | custom |
| 9061 | LG G5 (LG-H850) | 530 | 472 | 10 | QQ3A.200605.001 | 2b57b7b8d1 | custom |
| 19714 | Xiaomi Mi 5 | 530 | 502 | 13 | TQ1A.230205.002 | 1678810914 | custom |
| 18965 | ZUK Z2 Plus | 530 | 502 | 13 | TQ1A.230105.001.A2 | eng.nobody.20230204.105502 | custom |
| 14311 | Xiaomi Mi 5 | 530 | 502 | 12 | SQ1D.220205.004 | 1645371426 | custom |
| 12263 | Xiaomi Mi 5 | 530 | 502 | 11 | RQ3A.210805.001.A1 | eng.inkype.20210817.213949 | custom |
| 18096 | Nokia 8 | 540 | 502 | 13 | TD1A.220804.031 | 1667530977 | custom |
| 14175 | Nokia 8 | 540 | 502 | 12 | SQ1D.220205.003 | eng.build.20220214.204801 | custom |
| 15397 | LG V30 (LG-H930DS) | 540 | 502 | 12 | SP2A.220505.002 | 1653474914 | custom |
| 12489 | Xiaomi Mi 6 | 540 | 502 | 11 | RKQ1.201004.002 | 21.9.1 | custom (INFERRED: Xiaomi never released Android 11 for the Mi 6) |
| 11350 | Oculus Quest | 540 | 529 | 10 | QQ3A.200805.001 | 15849800145900000 | official Quest build |
| 12292 | Oculus Quest | 540 | 555 | 10 | QQ3A.200805.001 | eng.rpalan.20210404.160535 | Quest engineering build |
| 47699 | OnePlus 5 (A5000) | 540 | 555 | 10 | QKQ1.191014.012 | 2012030314 | stock build id; driver origin unresolved (see R9.1) |

Reading for "which official firmware would carry a build we do not hold":
- 454: Sony Xperia XZ1 firmware 47.2.A.11.228 (Android 9) and the Pixel 2 Android 11 beta RPB1.200504.020. Both are MSM8998 builds; whether they are the same git revision is unknown. Every 454 report on an Adreno 530 is a custom ROM, so the 530-family (msm8996) 454 blob those ROMs use came from some vendor tree not identified here.
- 472: only two custom-ROM reports (Mi 5 and LG G5, both Android 10). No official firmware identified.
- 502: only custom ROMs; several 502 revisions are already held.
- 529: Quest 1 public firmware.
- 555: Quest 1 (engineering build in the listing; later public Quest 1 firmware is the probable carrier, INFERRED) and the unresolved OnePlus 5 report.

---

# R10. What bounds information driver 512.384 gives the A5xx hardware, regardless of features

Tools: llvm-objdump listings (`out/old_all.s` for the 384 Vulkan blob, `out2/all_502c.s`, `out2/llvm384.s` for the 384 shader compiler, `tools3/out/gsl_v384.s` for libgsl), Ghidra 11.3.2 decompiler corpus (`tools3/out/dec_384.c`, `dec_502.c`), small scanners in `tools4/` (`k32.py` constant materialisation, `bit5.py` bit tests, `ls4.py` load-state sites), llvm-mc for the patch encoding. Register and field names are from the public Mesa files (a5xx.xml, fd5_emit.c, ir3_a4xx.c; copies in `work/trawl/mesa_ref_r10/`). Nothing was executed.

Summary of the answer: 384 always programs a per-binding size for storage buffers (from the descriptor range), for storage images (from the view) and for uniform buffers (16 bits), on every draw and dispatch, with no dependence on any feature or setting. Whether the hardware then enforces them is a hardware question; two points decide it and neither can be read from the driver: the unit of the storage-buffer size, and what the hard-coded "constant out-of-bounds check disable" bit actually disables.

## R10.1 Storage buffers

### Descriptor write: the size is the clamped descriptor range, in bytes -- MEASURED

- 384 descriptor-write routine 0x106920 (class 2 = STORAGE_BUFFER and STORAGE_BUFFER_DYNAMIC, bit 0x04 of the R2 table). Each binding has a 0x28-byte entry in the table at set+0x3e0. For a buffer descriptor, 0x107260..0x107274:
  `x2 = [buffer+0x148]` (buffer size); `x17 = x2 - offset`; `x16 = min(range, x17)` (`cmp x16,x17; csel lo`); `str w16,[x9]` with x9 = entry+0x12; the GPU address (buffer base + memory offset + descriptor offset) goes to entry+0x18 (`stur x7,[x9,#6]`).
- So the stored size is min(VkDescriptorBufferInfo.range, bufferSize - offset) as 32 bits, unshifted bytes. VK_WHOLE_SIZE (all ones) therefore becomes bufferSize - offset. It is not the whole buffer and not a constant.
- The entry is in hardware layout. With the public A5XX_SSBO_1 definition (dword 0: FMT bits 8..15, WIDTH bits 16..31; dword 1: HEIGHT bits 0..15, DEPTH bits 16..31), a 32-bit write at byte 0x12 of the entry is exactly WIDTH (low 16 bits of the size) and HEIGHT (high 16 bits): the "size overflowing from WIDTH into HEIGHT" of Mesa's emit_ssbos.

### Flush: base and size are sent for every draw/dispatch -- MEASURED

- Flush 0xeea90, storage loop 0xf12c4..0xf1364 (x28 = entry+0x10):
  - 0xf12d0 writes the FMT byte (entry+0x11): 0x4b (TFMT5_32_UINT) or 0x32, chosen from a per-stage usage mask of the bound shaders ([stage+0x140]+0xe8, indexed by binding). What 0x32 means for a buffer is UNDECODED.
  - 0xf12dc/0xf12f4 copy entry dwords 0..3 to the SSBO_0 array.
  - 0xf12ec..0xf1300: base = [entry+0x18] + [entry+0x20] + dynamicOffset[i], the dynamic-offset array being cmd+0x8f0 (0xf12d4, 0xf12f0).
  - 0xf12f8..0xf131c: if setting S 0xd20 == 1 the 64-bit base goes to the SSBO_2 array (0xf1310), otherwise its low 32 bits go into SSBO_0 dword 0 (0xf131c). S 0xd20 defaults to 0 and the A5x chip routine sets it to 1 (this+0xda4 = 1 in 0xe51d8), so on the 530 the 64-bit form is used.
  - 0xf1320/0xf132c copy entry dwords 4..5 (FMT, WIDTH, HEIGHT) unchanged to the SSBO_1 array.
  - 0xf1348..0xf1358: (size at entry+0x12 - constant) / stride is stored at cmd+0x1b8[...]: the run-time array length handed to the shader. This confirms the stored size is in bytes.
- Emitter 0xf9fe0 (called from the flush; second call with a different target under settings S 0xd40/S 0xd78), last block: CP_LOAD_STATE4 packets to state block 0xe (graphics) or 0xf (compute), i.e. the public SB4_SSBO / SB4_CS_SSBO: state type 2 (two dwords per unit, the base addresses; only when S 0xd20 == 1), state type 0 (four dwords per unit), state type 1 (two dwords per unit, the sizes). Type constants are the 8-byte literals at 0x13cf0 ({2,0}) and 0x14010 ({1,0}).
- Dynamic-offset storage buffers: same path. The dynamic offset is added to the base at flush time; the size is not recomputed, it stays min(range, bufferSize - offset) from the descriptor write. With an explicit range that is the correct window. With VK_WHOLE_SIZE on a dynamic buffer the window keeps its full length while the base moves, so it reaches past the end of the buffer by the dynamic offset (INFERRED from the arithmetic).

### Does the hardware enforce it, and in which unit -- UNDECODED

- Mesa's a5xx driver states that loads and stores past the programmed size are dropped and that the unit is dwords (it programs DIV_ROUND_UP(size, 4)). The blob programs the byte count with FMT = 32_UINT. If Mesa's unit is right for the blob's instruction form too, the limit the hardware sees from 384 is four times the descriptor range: accesses up to 4 x range would pass, anything beyond would be dropped. If the blob's shader instruction presents a byte offset, the limit is exact. The driver alone cannot settle this; it needs the compiler's output or a device test (a compute shader reading a storage buffer at indices just past range and just past 4 x range, with a recognisable neighbour allocation).
- Storage images use the same entry and the same load-state packets, and there WIDTH/HEIGHT/DEPTH are texel counts (see R10.4), which by analogy supports "elements of FMT", i.e. dwords for 32_UINT (INFERRED).

### 502c -- no difference found (MEASURED for the points checked)

- Descriptor write 0xaea00: 0xaf4d0..0xaf4e8 is the same min(range, size - offset) stored as 32 bits at entry+0x12, base at entry+0x18. Emitter 0xa1a00 has the same three packets and the same state blocks.

## R10.2 What the shader uses for storage buffer access

- MEASURED. The 384 compiler library contains the mnemonics `ldgb`, `stgb`, `ldib`, `stib`, `getbuf`, `getsize`, `resinfo` in its opcode-name table, the intrinsic names `llvm.qgpu.image.load/store`, `llvm.qgpu.atomic.*.oob`, and the statistic string "- CBs needing OOB : %8d". The library serves several GPU generations, so the name table does not prove what is emitted for A5xx.
- MEASURED, driver side. With S 0xd20 == 1 the buffer's GPU address is written only into the SSBO_2 state (array at flush frame +0x1600); the storage loop puts no address into a constant buffer. The only per-buffer value it gives the shader directly is the array length (cmd+0x1b8).
- INFERRED. The shader therefore has to reach the buffer through the SSBO slot, i.e. with the buffer-access instructions (Mesa's ldgb/stgb class), which is the path the hardware can bound. Raw address arithmetic would need the address in a constant, and the driver does not supply one. The compiled instruction stream itself was not looked at (UNDECODED).

## R10.3 Uniform buffers and SP_MODE_CNTL.CONSTOOBCHECKDIS

### How uniform buffers are presented -- MEASURED

- Descriptor write (class 1, 0x106b24..0x106b40): 0x18-byte entry {GPU address, 8 bytes, min(range, bufferSize - offset) as 64 bits}.
- Flush, loop at 0xf0f9c.. (the same loop that contains the LB-1 site): per stage, 16 slots; address = entry[0] + entry[1] + dynamicOffset (array cmd+0x8c0[stage]) stored as 64 bits (0xf1000), and the LOW 16 BITS of the size stored as a 16-bit value (0xf1004, `strh`).
- Emitter 0xf9fe0: two CP_LOAD_STATE4 packets per stage to state block 6 (stages 0..4) or 7 (compute); these block numbers are not named in the public enum. State type 2 carries the 64-bit pointers (two dwords per buffer), state type 1 carries the sizes, 16 bits per buffer, four buffers per unit.
- So uniform buffers are a pointer table plus a 16-bit size table, not copied constants. The size is truncated to 16 bits: a range of exactly 65536 bytes is programmed as 0. The unit the hardware expects is UNDECODED.

### CONSTOOBCHECKDIS -- MEASURED (value and who sets it), INFERRED (bit position and meaning)

- The name comes from libgsl's command-stream checker (`a5x_check_rcc_consistency_rules`, a debug validator with 1,836 rule strings). Its rule "device->vmmSP_MODE_CNTL.bits.CONSTOOBCHECKDIS==1" (0x902d4..0x90328 and 0x93654..0x936a8) fires when `(SP_MODE_CNTL & 0x18) == 0x10`. From the neighbouring rule (0x90118..0x90124) bit 4 is UAVCONSTANTSEN (public name SSBO_CONSTS_ENABLE). So CONSTOOBCHECKDIS is bit 3, and Qualcomm's own rule is: when UAV constants are enabled, the constant out-of-bounds check must be disabled.
- 384 Vulkan: the shadow of SP_MODE_CNTL (register 0x0ec2) is the byte at hwstate+0x38c. Its only writer is `strb #0x1e` at 0x1013f0 in the hardware-state initialiser 0xfffc8. It is emitted with packet header 0x480ec201 at 0xf7a00/0xf7a3c (0xf7840), 0x1014f8 (0xfffc8) and 0x14b5c8 (0x14b488). 0x1e = bits 1, 2, 3, 4: F16_NO_INF, CONSTANT_DEMOTION_ENABLE, CONSTOOBCHECKDIS, UAVCONSTANTSEN. Mesa's a5xx driver writes SSBO_CONSTS_ENABLE | CONSTANT_DEMOTION_ENABLE | 0x8, i.e. it also sets the same, publicly unnamed, bit 3.
- No setting, feature or per-pipeline state feeds that byte. HLSQ_MODE_CNTL (hwstate+0x3bc) is 1 plus bit 1 from setting S 0x17d0.
- What the bit disables is UNDECODED, with two readings. (a) A check on the constant-register index: Mesa notes that with SSBO_CONSTS_ENABLE the image/SSBO descriptors appear in the shader's constants at c448 + slot, beyond the shader's own constant length, which would explain why Qualcomm's rule couples the two bits; under this reading the bit says nothing about uniform-buffer ranges. (b) A check of uniform-buffer reads against the 16-bit sizes; under this reading those sizes are not enforced in any 384 process and reads past the range are ordinary reads inside that process's GPU address space. The driver does not distinguish the two. A device test decides it: read a uniform buffer past its range and see whether zeros or neighbouring data come back.
- 502c: identical. Initialiser 0xa7d80 stores the constant 0x1e (hwstate+0x460); emit sites 0x9eb8c, 0xa8e00, 0xf37e8. The robustness2 path of 502c (R6) does not touch it.

## R10.4 Texel fetch, image load, storage images

- MEASURED. The A5x rule set in libgsl has only SNORMMODE (bit 0) in TPL1_MODE_CNTL / SP_MODE_CNTL / RB_MODE_CNTL; the ISAMMODE rule exists only in the A6x rule function (0xa0798..). So A5xx has no register bit that selects out-of-range behaviour for texel fetch; there is nothing for the driver to choose.
- MEASURED. 384 TPL1_MODE_CNTL (hwstate+0x3b8, 0xfffc8) = 4 | 0x440 | highest-bank-bit << 7 | (setting S 0x1064 == 1) << 4. S 0x1064 defaults to 0. What bit 4 does is UNDECODED; SNORMMODE (bit 0) is 0. 502c is the same with setting S 0xed4.
- MEASURED. Storage images: the image view pre-builds the 0x28-byte state block at view+0x230 (routine 0x11c9c0): pitch at +0x234, bytes per pixel at +0x23c, FMT at +0x241, WIDTH at +0x242 (16 bits), HEIGHT at +0x244, DEPTH at +0x246, base address at +0x248. The descriptor write copies it into the same table as storage buffers (0x106920, class 5; storage texel buffers copy view+0x270) and the flush sends it with the same packets. So the image extent is always programmed. What the hardware does with a load or store outside it is not visible statically (UNDECODED); the Mesa note for a4xx/a5xx says out-of-range accesses are dropped.

## R10.5 The compiler's robust-buffer-access bit in 384

### Where the word is assembled and the smallest patch -- MEASURED (locations), INFERRED (that the patch has the intended effect)

- As in R6: the option template is in the compiler wrapper object held at [physical-device object + 0xcc0]; the third option word is at wrapper+0x1f0. In the physical-device initialiser 0xd2cd0 the word is built at 0xd53f8..0xd55e8. The value read at 0xd53f8 is carried through; 0xd550c `and x2,x10,#0xffffffffffffffbf` and 0xd5510 `orr x11,x2,x17,lsl #6` insert bit 6 from setting S 0x1024; 0xd5598/0xd55e4 replace bit 1 from setting S 0x1034; 0xd55e8 stores the result. The per-compile routine 0xe2c50 copies the template and changes bits 2, 3, 4 and 10 only.
- One-instruction file patch, all processes that load the patched file: at file offset 0xd550c replace `42 f9 79 92` (and x2,x10,#~0x40) by `42 01 7b b2` (orr x2,x10,#0x20). Bit 5 is then always set; bit 6 is still taken from the setting because the object is zero-filled (INFERRED, R6).
- Alternative one-instruction patch that keeps a switch: at 0xd5510 replace `4b 18 11 aa` by `4b 14 11 aa` (orr x11,x2,x17,lsl #5). Setting S 0x1024 then drives bit 5 instead of bit 6, so the config file or property turns it on; bit 6 (enableUseTextureForROSSBO) can no longer be set.
- Per process without touching the file: the bit is plain data. A wrapper running in the process can set bit 5 of the 32-bit word at [[physical-device object + 0xcc0] + 0x1f0] after the physical device exists and before the first pipeline is compiled; every later compile copies it. The physical-device object is the one at device+0x60. This has not been tried.

### Would setting it do anything in 384 -- MEASURED that the compiler reads it; effect UNDECODED

- 384 libllvm-glnext.so reads bit 5 of the third option word outside the dump routine: 0xa659d4 `ldr w0,[x8,#0x10]; ubfx w24,w0,#5,#1` passes it as flag 0x3f to the setter 0x800e28, which stores it at compile-context+0xb1 (0x80132c). It is copied to a second object at +0x7a (0x80208c, 0x803688), and read there at 0x89e950 (a flag getter) and at 0x950f98, where `[ctx+0x77] != 0 || [ctx+0x7a] != 0` gates a call to 0x956c38.
- So the flag is live in the 384 compiler: setting it changes compilation. What the gated code emits was not decoded. The 502c compiler has assert texts for a software check ("SwOOBCheckVReg", "cannot compute gv size for oob"); the 384 library is built without assert texts, so their absence there says nothing.
- Risk to state plainly: 384's driver never sets this bit, so this compiler path has presumably never run with this driver. If the generated code expects data the 384 driver does not supply, the result is wrong rendering rather than protection. It needs a device test before it is relied on.

## R10 corrections to earlier text

- recheck.md R6 said descriptor ranges were UNDECODED and that the libgsl assert string "points at the hardware constant-buffer out-of-bounds check being switched off; not followed further". Both are now followed: ranges are clamped and programmed (R10.1, R10.3), and the bit is hard-coded on in the Vulkan driver (R10.3). The string is a checker rule, not an assert on the live path.
