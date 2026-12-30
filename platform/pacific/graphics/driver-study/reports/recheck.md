# Recheck round (R1..R8)

Tool: Ghidra 11.3.2 PUBLIC (release zip ghidra_11.3.2_PUBLIC_20250415.zip, sha256 99d45035bdcc...b2dac2) run headless on OpenJDK 21.0.13,
static analysis only (import + auto-analysis + decompiler + reference manager). Nothing from the blobs is executed or loaded.
Query script: tools3/gx.py; raw query output under work/tools3/out/.
Tags: MEASURED (read from the blob with the tool named), INFERRED, UNDECODED.

Status: finished. Sections appear in the order they were completed (R8, R5, R1, R4, R6, R3, R2, R7), followed by "Tool notes".
Answered definitively: R1, R2, R3, R4, R5, R6, R8, and in R7 the reachability of LB-1..LB-4, LB-10 and LB-14. Still partly undecoded: LB-9 and LB-11 in R7, and the descriptor-range sub-question of R6.
Corrections to round-1 statements are marked CORRECTION here and in reports/latent_bugs.md and reports/diff_chain.md.

## R8. ioctl word 0x40080925 (KGSL type 0x09, nr 0x25) -- answered

Tool: llvm-objdump listing of libgsl.so plus its (unstripped) dynamic symbol table; cross-check of importers with readelf over all 223 local blobs. No Ghidra needed: libgsl keeps its function names.

- MEASURED. The word is built in exactly two functions of libgsl, in all three builds:
  - `gsl_context_setbinbaseoffset` (384 0x8a138, word at 0x8a1c4; 490 0xbd818/0xbd894; 502c 0xbdca8/0xbdd24). Argument block is 8 bytes `{u32 drawctxt_id, u32 offset}` (`stp w1, w2, [sp]`; size 8 passed in w3).
  - `ioctl_kgsl_device_setproperty` (384 0x131a98, word at 0x131adc; 490 0x1ec838; 502c 0x1ecda0), only on the branch `property type == 0xa`; every other property type takes a different ioctl.
- INFERRED (from the public msm_kgsl.h numbering, not from the blob): `_IOW(0x09, 0x25, 8 bytes)` is `IOCTL_KGSL_DRAWCTXT_SET_BIN_BASE_OFFSET`, a legacy A2xx/A3xx-era binning call. The function name in the blob (`setbinbaseoffset`) agrees.
- MEASURED. Failure handling: both functions return the result of the common ioctl helper (384 0x130098) unchanged to their caller; nothing is dereferenced on failure.
- MEASURED. Reachability: neither function is called from inside libgsl (no `bl`, no PLT stub, no relocated data pointer to 0x8a138 or 0x131a98 in 384), and no blob in any local driver set (Vulkan, GLESv2, EGL, adreno_utils, llvm-glnext, q3dtools; 384, 415, 490, all 502 sets) imports `gsl_context_setbinbaseoffset` or `ioctl_kgsl_device_setproperty`. The Vulkan and GLES drivers therefore never issue this ioctl.
- MEASURED (added later). libgsl 502c carries a static table of 44 ioctls at 0x207a58 (entries {code, name, enabled, log}); nr 0x25 is not in it, while the six sparse ioctls are (IOCTL_KGSL_SPARSE_PHYS_ALLOC 0xc0200950, _PHYS_FREE, _VIRT_ALLOC 0xc0280952, _VIRT_FREE, SPARSE_BIND 0x40180954, GPU_SPARSE_COMMAND), all with enabled=1.
- Conclusion: the missing kernel entry for nr 0x25 cannot be hit by the Vulkan or GLES paths. Residual unknown: a library outside the sets held here (libC2D2, libOpenCL, libCB were not downloaded) could import it; that was not checked.

## R5. Scope of driver settings: per application or global -- answered (one sub-point open)

Tools: llvm-objdump listings + own cross-reference scripts (`tools2/xref.py`, relocation decoder `tools2/anal2.py`); hash arithmetic and dictionary search (`tools3/bf/*.c`, `tools3/propcheck.py`). The Ghidra decompiler was not needed for this item; nothing here disagrees with it.

### (a) qgl_config.txt paths -- MEASURED

- 384: the string `qgl_config.txt` (0x82163) is referenced only inside the settings initialiser 0xce690 (4 sites). It is appended with `strlcat` to a fixed directory: first `/data/vendor/gpu/` (0x82172, set at 0xcea50, `fopen` at 0xcedfc), then, if that open fails, `/data/misc/gpu/` (0x82184, set at 0xcee10, `fopen` at 0xcef6c). No process name, package name, pid or `%s` goes into the path. A third `fopen` (0xce96c) re-opens the same path when the settings object already exists (it `stat`s the file first).
- CORRECTION to the earlier statement "three fixed paths": `/data/local/tmp/vulkan/` (0x23ed4) is not a config path. Its only reference is vkCreateInstance 0x94530, where it is the directory tried first for `dlopen("libVKLayer_q3dtools.so")` followed by `dlsym("InitializeProfiler")` (0x94574..0x945b0). The config file is looked for in two directories only.
- 502c: same shape. `qgl_config.txt` (0x1f0bb) is referenced only in the settings initialiser 0x6cd18, with `/data/vendor/gpu/` (0x1f0ca) and `/data/misc/gpu/` (0x1f0dc); `/data/local/tmp/vulkan/` (0x1df6c) is referenced only from vkCreateInstance 0x41588 for the profiler library.

### (b) Property override: the prefix is `ro.vendor.qcom.adreno.qgl.` -- MEASURED (hash proof)

- Mechanism (384): the settings initialiser calls `property_list(callback 0xcfbf0, this)` at 0xcf030. For every system property the callback hashes the whole key (lower-cased, rotate-left-5 xor, function 0x132d70) and looks it up in the 443-entry table at 0x176110 (100 bytes per entry: u32 hash, then a 93-byte value buffer; laid out as an implicit binary search tree). On a match the property value is copied into the entry. Function 0xbaa68 later reads each entry by fixed index and writes the setting. There is no `property_get` with a built name and no prefix string in the binary, which is why the earlier pass could not find one.
- Recovery: 0xaf740 (config file) and 0xbaa68 (properties) handle the settings in the same order, so config-key hash and property-table hash can be paired. For each pair `table_hash xor key_hash` is one constant up to rotation, which is the signature of a fixed prefix. One key was identified by dictionary search: hash 0xd1582c37 = `DebugProcess` (the string setting at settings+0x68). That fixes the prefix hash exactly: 0x06513c58. The same calculation in 502c (where the hash has the seed 0x425534b3) is consistent with the same prefix only for a prefix length of 26 characters. A token search for 26-character dotted prefixes with that exact hash returns `ro.vendor.qcom.adreno.qgl.`.
- Check: hash(`ro.vendor.qcom.adreno.qgl.DebugProcess`) = 0x513d3ff2 = entry 19 of the 384 table; with the seed it is 0x81a872de = entry 96 of the 502c table. The seeded value is also present in 415 (7331a27), 415 (994be9a), 490, 502a and 502e. So every build in the chain uses `ro.vendor.qcom.adreno.qgl.<SettingName>`; 384 hashes without a seed, 415 and later with seed 0x425534b3.
- Namespace consequence (INFERRED from how Android treats `ro.` properties, not from the blob): `ro.*` properties can be set once per boot and not changed afterwards. They normally come from build.prop / vendor default.prop or an init script. So this mechanism is global to the device and fixed at boot. A running shell cannot flip one per test run; a change needs a reboot (or setting it before first use in an init script).
- Not done: only one setting name (`DebugProcess`) was recovered. The other 442 (384) / 530 (502c) names remain hashes. The hash function and seed are now known, so any guessed name can be checked with `tools3/propcheck.py <Name>`.

### DebugProcess: a process-name filter, but only for the debug group -- MEASURED

- 384 0xcf894..0xcf8bc, after the config file and the properties have been applied: if the string setting at settings+0x68 is non-empty and `strcmp(setting, __progname) != 0`, the driver calls 0xc0ab0. Same code in 502c at 0x6e084..0x6e0ac (string at settings+0x6c, reset routine 0x133520).
- 0xc0ab0 is not a full reset. It rewrites settings+0x5c, +0x60, +0x64, the DebugProcess string itself, and +0x268..+0x2d0, then tail-calls vtable slot +0x30 (0xe8798), which clears 0x17fc..0x187c of the object passed in x0 (the same pointer 0xc0ab0 received; not confirmed to be the settings block). Every other setting keeps its overridden value.
- Meaning: `DebugProcess=<name>` in qgl_config.txt (or the `ro.` property) restricts that small group to one process. The fields are not all decoded; +0x64 is the profiler mode (see below). It does not make the other settings per-process.
- Caveat (INFERRED, general Android knowledge, to be measured on the device): `__progname` is the basename of argv[0] as bionic saw it at process start. For zygote-forked apps this is not reliably the package name.

### (c) 490 and later: the libadreno_app_profiles.so hook -- MEASURED in 502c

- Call site: settings initialiser 0x6cd18 at 0x6de6c..0x6dff0. Condition: setting word at settings+0x14e0 == 1 and the device-info object `[this+0x68]` is non-null. Then `dlopen("libadreno_app_profiles.so", RTLD_NOW)`, `dlsym("ApplyApplicationProfile")`, call, `dlclose`.
- Arguments: x0 = a static table of five driver callbacks at 0x13b070 (0x5d888, 0x5da30, 0x5da08, 0x5da58, 0x5daa8); x1 = the settings manager object; x2 = a small struct `{u64 0, u32 1, u32 [devinfo+0xfdc], u32 [devinfo+0x128] or 0}`. No application name, engine name or VkApplicationInfo pointer is passed.
- What it can change: callback 0x5d888 takes a record. Record type 2 is "set setting by name": the name is hashed with the driver's seed and looked up in the same 531-entry table the properties use (0x141280); the value string is stored there and applied by the property override 0x12bea0 immediately afterwards (0x6dff8). So a profile can set any setting a property can. Other record types are appended to two lists on the settings object (+0x88, +0xa0); their consumers were not traced. The other four callbacks are allocate/free helpers.
- So per-application behaviour in 490+ lives entirely in that external library: it has to identify the application itself and call back. None of the seven A5x driver sets examined ships a `libadreno_app_profiles.so`, so with those sets the hook does nothing unless such a library is added.
- Enable switch (MEASURED, Ghidra decompile of 0x6cd18 and 0x8e120): the hook runs only if the setting word at settings block +0x14e0 is 1. Its compiled-in default is 1. The A5x chip routine 0x8e120 clears it unconditionally (last block of the routine, `[this+0x1598] = 0`; the settings block starts at this+0xb8, so this+0x1598 is settings+0x14e0). CORRECTION: an earlier note in this file's working draft placed that clear at 0x8e284; that instruction writes a different word (this+0x14e0 = settings+0x1428). So on Adreno 530/540 the hook is off unless qgl_config.txt turns the setting back on: the config file is applied between the chip routine and the hook test. In 502c the properties are applied only after the hook, so a property cannot enable it there.
- 490 differs in detail (MEASURED, Ghidra decompile of 0x6a178): order is chip routine, config file, properties, then the hook if settings+0x14ac == 1 (default 1, cleared by the 490 chip routine 0x8b268 the same way), then properties and config file again. The first argument is a single callback (0x6b850), the same routine `property_list` uses: it takes (key, value, manager) and stores the value in the property table by hashed key. So in 490 a profile can do exactly what a property can, and both the file and a property can enable the hook.

### (d) Anything keyed on VkApplicationInfo -- MEASURED

- vkCreateInstance reads exactly one field of pApplicationInfo: apiVersion (+0x2c) at 384 0x9434c and 502c 0x413c4. pApplicationName (+0x10) and pEngineName (+0x20) are never loaded in that function in either build.
- The seeded-hash loop in 502c vkCreateInstance (0x4128c..0x41378) hashes the enabled extension names, not application names. The `strcasecmp` loops at 0x51640 and 0x5d6b0 are binary searches over the 239-entry entry-point name table (GetProcAddr), not application matching.
- Not excluded: a later consumer of the stored create-info outside vkCreateInstance. No string compare against an application-name literal exists in either binary (no such literals in the string tables).

### Other global switches seen on the way -- MEASURED

- `debug.vulkan.profiler`: when the setting at settings+0x64 is 2 (its default in 0xc0ab0), the driver reads this property with `property_get_bool` (384 0xcf96c) and, if true, vkCreateInstance loads `/data/local/tmp/vulkan/libVKLayer_q3dtools.so` (fallback: the default library path) into the process. This is a `debug.` property, settable from a shell at any time, and it takes effect in every process that creates a Vulkan instance afterwards. On a high-trust device this is a code-loading path worth knowing about.

### Conclusion per build

| Mechanism | 384 | 415 | 490 / 502c | Scope |
|---|---|---|---|---|
| `/data/vendor/gpu/qgl_config.txt`, else `/data/misc/gpu/qgl_config.txt` | yes | yes (same strings) | yes | Global file. Read by each process when it initialises the driver, so a change applies to processes started afterwards. |
| `ro.vendor.qcom.adreno.qgl.<Setting>` properties | yes (unseeded hash) | yes (seeded) | yes (seeded) | Global, and fixed at boot because of the `ro.` namespace. Applied after the config file in 384, 490 and 502c, so a property wins over a file line (exception: in 490, if the profile hook runs, the file is applied once more at the end). |
| `DebugProcess` key | yes | not re-checked | yes | Per process name, but only for the debug group of settings. |
| `libadreno_app_profiles.so` / `ApplyApplicationProfile` | absent | absent (string not present) | present | Per application, but only if that library exists on the device (none of the examined sets ships it) and only if the enable setting is on; the A5x chip routine turns it off, a config line can turn it back on. |
| VkApplicationInfo names | not used at instance creation | not re-checked | not used at instance creation | none found |
| `debug.vulkan.profiler` | yes | yes (string present) | yes | Global property, changeable at run time; loads a library per process. |

Plainly: in every build the functional settings (extension gates, feature overrides) are device-global. There is no per-application or per-process switch for them in the driver itself. The only per-process control is the debug group via `DebugProcess`, and the only per-application control is the optional profile library in 490+.

## R1. Sparse memory in 512.502 (3b5766d), with 490 and 384 -- answered

Tools: Ghidra 11.3.2 headless (whole-program decompile of all 1,344 functions, written to `work/tools3/out/dec_502.c`; reference lists) on a database where I had applied the jump tables myself (see "Tool notes" at the end). Relocations: Ghidra printed "ELF Dynamic table appears to have been stripped" but did apply the packed relocations; its GOT labels for the three imports (`PTR_gsl_memory_bind_0023f4e8` etc.) match my own decoder (`tools2/anal2.py`). Cross-checked against the llvm-objdump listing. No disagreement between the two on any point below.

### What the three wrappers are -- MEASURED

The routine at 0x785b8 (called from vkCreateInstance at 0x4125c) builds the physical-device object and fills a table of libgsl entry points at object+0x130. Each slot is chosen between the plain libgsl import and a logging wrapper by one global flag byte (0x151070). 0x7cac8, 0x7cbb0 and 0x7d5a0 are the logging wrappers for `gsl_memory_phys_alloc_pure` (slot +0x80), `gsl_memory_virt_alloc_pure` (slot +0x88) and `gsl_memory_bind` (slot +0xe0). That is why they have no direct callers. Installing the table calls nothing.

### Every use of the three slots -- MEASURED

Searching the complete decompiled program for calls through `[[obj+0x58]+0x68]+0x80 / +0x88 / +0xe0` gives exactly three sites, the same three the listing-based scan found:

| Slot | Site | Enclosing routine | Reached from |
|---|---|---|---|
| virt alloc (+0x88) | 0xda9f0 | memory-object create 0xda6d8 | memory kind 3 only |
| phys alloc (+0x80) | 0xdaa38 | memory-object create 0xda6d8 | memory kind 4 only |
| bind (+0xe0) | 0x85848 | 0x85748 | vkQueueBindSparse only (three call sites: 0x5b0a8, 0x5b400, 0x5b5d0) |

The other indirect calls with the same slot offsets (0x55814, 0x6badc, 0x61b40, 0xbd8bc, 0x4b4b4, 0x78e74) are C++ virtual calls or a callback on a different object; none uses the libgsl table.

The memory kind is the low three bits of a flags word given to 0xda6d8 (switch at 0xda8f8): 0 host memory, 1 `gsl_memory_alloc_pure` (ordinary), 2 no allocation yet (placeholder for a resource that is bound later), 3 virtual range, 4 sparse physical pool, 5 import.

Where each kind comes from, for all 30 callers of 0xda6d8:

- 22 callers pass a constant: 0x19, 0x8019, 0x8011, 0x8009, 0x8409, 0x8039, 0x59 (all kind 1), or 0x1805 / 0x181d (kind 5). These include the one call in vkCreateDevice (0x44c38, value 0x19).
- 0xb0940 (two calls) passes 0 or 1. 0x68230 passes its caller's value; its only caller 0xae238 passes 0 or a 0/1 flag. 0xd9b20 (two calls) forwards a request prepared at 0xd9a4c..0xd9a88 from the constant 0x8419 (kind 1).
- vkAllocateMemory (0x51e74): kind 5 for imports, otherwise the kind stored for the chosen memory type.
- 0x87e60 (called by the common buffer/image create 0x6b8e8): the kind stored in the resource, which vkCreateBuffer (0x459c8) and vkCreateImage (0x45ca8) compute as `flags & VK_*_CREATE_SPARSE_BINDING_BIT ? 3 : 2`. Internal images (swapchain and similar: 0x64f80, 0x73010, 0x8a0b8) pass constants that give kind 1 or 0.

Memory types (table built at 0x7a734..0x7a8b8 in 0x785b8): types 0..2 are kind 1; two more kind-1 types are added if the VK_KHR_external_memory support word (settings+0x14f4) is 1; two kind-4 types are added only if settings+0x1480 (the sparseBinding setting) is 1.

### (a) Reachability -- answered, MEASURED

- Instance creation: none of the three is called.
- Device creation: none (the only allocation there is kind 1).
- Ordinary non-sparse use: none. Plain vkAllocateMemory uses kind 1 (or 5 for imports); vkCreateBuffer and vkCreateImage without the sparse-binding flag use kind 2, which allocates nothing.
- `gsl_memory_virt_alloc_pure` is called only from vkCreateBuffer / vkCreateImage with the sparse-binding (or sparse-residency) create flag. The driver does not check that the feature was enabled; the flag alone selects the path.
- `gsl_memory_phys_alloc_pure` is called only from vkAllocateMemory on one of the two sparse memory types, and those types exist only when the sparseBinding setting is 1.
- `gsl_memory_bind` is called only from vkQueueBindSparse.

With default settings on this driver an application that never sets a sparse create flag and never calls vkQueueBindSparse cannot reach any of the six sparse ioctls.

### (b) How sparseBinding / sparseResidency are decided -- answered, MEASURED

They are plain settings. 0x785b8 copies settings+0x1480 .. +0x149c into the feature block (sparseBinding, residencyBuffer, residencyImage2D, residencyImage3D, residency2/4/8/16Samples) and settings+0x14b8 into residencyAliased. The defaults are all 0 (cleared at 0x6dad4..0x6dae0). The only other writers of those words are the config-file routine (0x128964.. for the eight words) and the property routine (0x131790..). The A5x chip routine does not touch them. There is no chip-id test and no kernel probe: the driver never asks the kernel whether sparse is supported. libgsl has a static table of 44 ioctls with an "enabled" flag per entry (0x207a58; the six sparse entries are present and enabled in the file); I found no code that updates it from a probe.

So on this driver sparse is off for every chip unless a qgl_config.txt line or a `ro.vendor.qcom.adreno.qgl.*` property turns it on. Turning it on does two things: reports the features, and adds two memory types.

### (c) Kernel error from these calls -- answered, MEASURED

- libgsl 502c: the ioctl helper (0x1eac48) retries on EINTR/EAGAIN, logs the failure with `strerror`, and maps errno to a libgsl code: a small table for errno up to 24, -10 for 110, otherwise -2. ENOTSUPP (524) and EOPNOTSUPP (95) both give -2. The three `ioctl_kgsl_sharedmem_*` routines free their temporary and return that code.
- Vulkan side: 0xda6d8 maps the libgsl code through a jump table: 0 continues, -4 gives VK_ERROR_OUT_OF_DEVICE_MEMORY, and any unlisted code including -2 gives VK_ERROR_INITIALIZATION_FAILED (-3). The bind routine 0x85748 does the same (-3 for -2). The result is returned to the caller of vkCreateBuffer / vkCreateImage / vkAllocateMemory / vkQueueBindSparse.
- No crash path on the error itself. One wart: vkAllocateMemory stores the (partly built) memory object handle to `*pMemory` even when it returns an error, so a caller that ignores the result code would hold a handle with no GPU memory behind it. INFERRED consequence; the store is MEASURED (0x51e74 followed by the unconditional store).

On the target kernel (ioctls present, all returning an error), enabling the sparse features by setting would therefore advertise sparse binding and then fail every sparse buffer/image creation with VK_ERROR_INITIALIZATION_FAILED. Nothing else changes: ordinary allocations do not go through the sparse memory types.

### 490 (e883189) -- same, MEASURED

Same source functions (Ghidra shows the same symbol hashes): memory-object create at 0xd5ad8 with the same two slot calls, bind routine 0x82b58 called only from vkQueueBindSparse (0x58ac8, three sites), vkCreateBuffer with the same `flags & 1 ? 3 : 2`. sparseBinding is settings+0x144c, default 0, not written by the 490 chip routine, and gates the sparse memory types the same way.

### 384 -- same design, and its libgsl has no sparse support at all, MEASURED

384's Vulkan blob has the same structure (memory-object create 0x1320b0 with slot calls at +0x80/+0x88; bind in 0xde710). sparseBinding is settings+0x13a8, default 0. In 384's libgsl the four routines `ioctl_kgsl_sharedmem_phys_alloc`, `_virt_alloc`, `_bind`, `_bind_sync` are 8-byte stubs that return -6 without issuing an ioctl. So on the 384 set the sparse ioctls are never issued whatever the settings are.

## R4. Chip routine and settings order in 490 and 502c; robustness2, 16-bit storage, float16 -- answered

Tools: Ghidra 11.3.2 decompile of the chip routine, the settings initialiser, the extension enumerator, the physical-device initialiser and vkGetPhysicalDeviceFeatures2/Properties2/vkCreateDevice; defaults evaluated from the decompiled initialiser with `tools3/defs.py`; tables built by `tools3/exttab.py`. Full per-extension tables: `reports/ext_table_502c.txt` (81 extensions) and `reports/ext_table_490.txt` (78).

### Layout -- MEASURED

- 502c: the settings block is embedded in the settings object at +0xb8. Extension i (name table 0x139008) is advertised when `settings[0x14ec+4i] == 1`, `settings[0x1630+4i] == 0` (hidden flag) and `settings[0x1774+4i]` matches instance/device; spec version at `settings[0x18b8+4i]` (enumerator 0x430d8).
- 490: block at +0x84; 78 extensions, name table 0x134008, support words at settings+0x14b8, hidden at +0x15f0 (enumerator 0x420b8).
- The chip routine is one function for the whole A5x family (502c 0x8e120, 490 0x8b268; same source function by symbol hash). It tests the internal chip id for 0x40021c first, then switches on id - 0x4001f8.

### What the chip routine clears -- MEASURED (identical lists in 490 and 502c except where noted)

Cleared for every A5x chip, including 530 (0x400212) and 540 (0x40021c):

VK_EXT_depth_range_unrestricted, VK_EXT_subgroup_size_control, VK_KHR_shader_float16_int8, VK_KHR_spirv_1_4, VK_EXT_astc_decode_mode, VK_KHR_buffer_device_address, VK_EXT_scalar_block_layout, VK_EXT_vertex_attribute_divisor, VK_EXT_host_query_reset, VK_KHR_shader_subgroup_extended_types, VK_EXT_separate_stencil_usage, VK_IMG_filter_cubic, VK_EXT_filter_cubic, VK_KHR_image_format_list, VK_KHR_16bit_storage, VK_QCOM_render_pass_transform, VK_EXT_transform_feedback, VK_EXT_provoking_vertex, VK_KHR_depth_stencil_resolve, VK_KHR_shader_float_controls, VK_KHR_vulkan_memory_model, VK_EXT_descriptor_indexing, VK_KHR_draw_indirect_count, VK_KHR_uniform_buffer_standard_layout, VK_EXT_sample_locations; in 502c also VK_KHR_imageless_framebuffer and VK_EXT_robustness2 (490 has no robustness2 entry and leaves imageless_framebuffer at its default 0).

Cleared for every A5x chip except 540 (so cleared on 530, kept on 540): VK_EXT_fragment_density_map and VK_EXT_fragment_density_map2. fragment_density_map defaults to 1, so on 540 it stays advertised; fragment_density_map2 defaults to 0 in both builds, so it is off on both chips unless overridden.

The requested list, 502c, final state without overrides:

| Extension | default | 530 | 540 |
|---|---|---|---|
| VK_EXT_fragment_density_map | 1 | cleared | kept (1) |
| VK_EXT_fragment_density_map2 | 0 | 0 | 0 (not cleared, but default 0) |
| VK_KHR_draw_indirect_count | 1 | cleared | cleared |
| VK_KHR_shader_float16_int8 | 1 | cleared | cleared |
| VK_KHR_16bit_storage | 1 | cleared | cleared |
| VK_EXT_descriptor_indexing | 0 | cleared | cleared |
| VK_KHR_depth_stencil_resolve | 1 | cleared | cleared |
| VK_KHR_image_format_list | 1 | cleared | cleared |
| VK_EXT_robustness2 | 0 | cleared | cleared |
| VK_EXT_subgroup_size_control | 1 | cleared | cleared |
| VK_KHR_spirv_1_4 | 1 | cleared | cleared |
| VK_KHR_imageless_framebuffer | 0 | cleared | cleared |
| VK_KHR_timeline_semaphore | 0 | 0 (not touched) | 0 (not touched) |

490 is the same row for row, minus robustness2 (absent), and imageless_framebuffer is not written by the chip routine (default 0).

Other writers of the extension words in the initialiser (both builds): Android SDK level from `ro.build.version.sdk` before the chip routine (below 30: buffer_device_address, shader_subgroup_extended_types, uniform_buffer_standard_layout off; below 29: driver_properties, depth_stencil_resolve, vulkan_memory_model off; below 28: AHB external memory off). The target reports SDK 34, so none applies. After all overrides: spirv_1_4 is cleared if the configured API version is below 1.1; and if the setting word at settings+0xd70 (502c) / +0xd6c (490) is 1, a group is forced on (502c: uniform_buffer_standard_layout, shader_subgroup_extended_types, spirv_1_4, buffer_device_address, render_pass_transform, descriptor_indexing, provoking_vertex), otherwise the API minor version is forced to 1. A final chip hook (502c 0x8e058) turns fragment_density_map on if fragment_density_map2 is on; it clears no extension.

### Is the settings file still applied after the chip routine -- yes, MEASURED

- 502c (0x6cd18): defaults, SDK-level clears, chip routine (0x6de58), config file (0x11d4e8), optional profile hook, properties (0x12bea0), fix-ups, chip hook.
- 490 (0x6a178): defaults, SDK-level clears, chip routine, config file (0x1187c0), properties (0x126a10), optional profile hook, fix-ups, chip hook.
- Both the config-file routine and the property routine contain a store to every one of the 81 (78) support words, so every extension in the tables can be switched by a line. A line overrides the chip routine. The key names are hashed and not recovered, so the line to write is only known where the name is guessable; a guess can be checked with `tools3/propcheck.py`.
- Advertising is not the same as working: these lines make the driver report the extension. Whether the A5x code paths behind it work is not decided by static analysis.

### robustness2 in 502c -- MEASURED

- Features: the physical-device initialiser writes robustBufferAccess2 = 1, robustImageAccess2 = 1 and nullDescriptor = 1 together, exactly when the VK_EXT_robustness2 support word (settings+0x15a8) is 1 (0x7aa6c..0x7aa80). Otherwise all three stay 0. No chip id and no other setting is involved. vkGetPhysicalDeviceFeatures2 copies the three words; vkCreateDevice fails with VK_ERROR_FEATURE_NOT_PRESENT if one is requested while 0.
- Properties: robustStorageBufferAccessSizeAlignment = settings+0x1264 (default 1) and robustUniformBufferAccessSizeAlignment = settings+0x1268 (default 16). Both are plain settings with config-file and property writers; the chip routine does not write them.
- So forcing the extension on for 530/540 with one line makes the driver report all three features with alignments 1 and 16. What the driver then does differently when a device is created with them is not decoded here.

### 16-bit storage and shaderFloat16 feature bits -- MEASURED

| Build | shaderFloat16, shaderInt8 | storageBuffer16BitAccess | other three 16-bit storage bits |
|---|---|---|---|
| 384 | both 1 exactly when the VK_KHR_shader_float16_int8 support word (settings+0x1400) is 1 | copy of the VK_KHR_16bit_storage support word (settings+0x1458) | constant 0 |
| 502c | both 1 exactly when settings+0x14fc is 1 | copy of settings+0x15c4 | constant 0 |

In both builds the feature bits are derived from the extension support words and nothing else. There is no separate feature setting: a line that turns the extension on also turns the feature bit on. uniformAndStorageBuffer16BitAccess, storagePushConstant16 and storageInputOutput16 cannot be turned on by any setting.


## R6. robustBufferAccess at vkCreateDevice: where it is consumed -- answered

Tool: Ghidra 11.3.2 decompiler output for vkCreateDevice (384 0x96118, 502c 0x43540), the physical-device initialiser (384 0xd2cd0, 490, 502c 0x785b8) and the per-compile option routine (384 0xe2c50); llvm-objdump for the instruction-level check of every store to the option word; llvm-objdump of libllvm-glnext.so for the option names.

### The application's enable is checked and then dropped -- MEASURED (384 and 502c)

- vkCreateDevice reads VkDeviceCreateInfo only at +0x08 (pNext), +0x14/+0x18 (queue infos), +0x30/+0x38 (extension names) and +0x40 (pEnabledFeatures). pEnabledFeatures, and the VkPhysicalDeviceFeatures2 in pNext (sType 0x3b9bb078), are compared word by word (55 words) with the supported set; a requested-but-unsupported feature returns -8 (VK_ERROR_FEATURE_NOT_PRESENT). Nothing from the enabled-feature block is stored in the device object and the create-info pointer is not passed to any other routine. 502c is the same, plus one second pass over pNext that only copies structures of sType 0x3b9f1f61.
- So a device created with robustBufferAccess=VK_TRUE and one created with VK_FALSE are identical inside the driver. There is no per-device robustness state.
- The reported value (features word 0) is the setting at S 0x12d0 in 384, default 1, written only by the config-file/property routine. It is a report flag, not a behaviour switch.

### The compiler flag exists but 384 and 490 never set it -- MEASURED

- libllvm-glnext.so (384 and 502c): `enableRobustBufferAccess` is bit 5 of the third option word, `allQGLCOptions[2]`, at options+0x10 (384 dump routine 0xa63838 at 0xa640bc; 502c dump routine 0x9f25a8 at 0x9f2e00, `ubfx x1,x9,#5,#1`). Neighbours in the same word: bit 0 disableDummyNonperspectiveIJPatching, 1 enableBindlessCBPreloadViaPreamble, 2 enableEarlyPreamble, 3 enableDeviceIndexAsViewIndex, 4 enableDispatchBaseForWorkgroupID, 6 enableUseTextureForROSSBO, 7..9 textureFormatForSSBO, 10 enableFSFovPatching.
- 384 driver side. The option template lives in the compiler wrapper object (0x280 bytes, created inside the physical-device initialiser 0xd2cd0 and stored at physdev+0xcc0); the third word is at wrapper+0x1f0. Every store to it in the initialiser (0xd53f8..0xd55d4) carries the value read at 0xd53f8 with only two changes: bit 6 from setting S 0x1024 and bit 1 from setting S 0x1034. The per-compile routine 0xe2c50 copies the template and changes bits 2, 3, 4 and 10 only (bits 3 and 4 from a per-pipeline flag word at [[pipeline+0x6e8]+0xf0]+0x50, bit 2 from setting S 0x102c, bit 10 from another per-pipeline flag). No instruction in the driver sets bit 5. INFERRED: the wrapper is allocated through the zero-fill path of the driver's allocator (third argument 1, calloc at 0x11ff58), so the untouched bits are 0.
- 490: same. The final value of the third word in the physical-device initialiser is (initial value & 0x1fefbd) plus terms for bits 1, 6, 12 and 21..28 only; bit 5 is carried from the freshly allocated object and never set. (502c uses the mask 0x1fef9d, i.e. it drops bit 5 and replaces it with the term below.)
- Hand scan vs tool: the earlier hand scan found the option name in the compiler but not its producer; the decompiler output plus an instruction-level check of all stores agree that there is none in 384/490.

### 502c sets it from the robustness2 setting, not from the application -- MEASURED

- 502c physical-device initialiser 0x785b8 (0x7b308..0x7b31c): bit 5 of the third option word = 1 if setting S 0x15a8 (the VK_EXT_robustness2 support word) is 1 and setting S 0xe64 is 0. S 0xe64 defaults to 0 (its bit 0 also feeds `disableDynamicCBCaching`); the A5x chip routine does not touch it.
- S 0x15a8 defaults to 0 and is cleared again by the A5x chip routine (R4), so on Adreno 530/540 the compiler flag is off by default. A qgl_config/property line that turns the robustness2 word on does three things at once: advertises the extension, sets the three robustness2 feature bits, and sets `enableRobustBufferAccess` for every shader compiled afterwards. It is decided once per physical device (per process), not per VkDevice and not per pipeline.
- Consequence for the "force robustness2 on 502" experiment: it is the only way to get the compiler's bounds code in any of the three builds, and it costs shader code for every application in that process, whether or not the application enabled anything.

### Vertex fetch -- MEASURED; descriptor ranges -- UNDECODED

- 384 vkCmdBindVertexBuffers (0x9e090) records, per binding, {GPU address of buffer + bind offset, (buffer size - bind offset) as 32 bits}. The draw-time flush (0xeea90, loop 0xf2dcc..0xf2e24) writes these three words to registers 0xe40a + 4*i, i.e. the per-binding fetch base and fetch size (register names taken from the public A5xx register database: VFD_FETCH[i].BASE_LO/BASE_HI/SIZE). This happens for every draw, whatever features were enabled, so the vertex-fetch limit is given to the hardware unconditionally. What the hardware does past the limit is not something a static read of the driver can show.
- Uniform/storage buffer ranges: no code that depends on the feature exists (see above), so whatever range handling there is, is unconditional. Whether the descriptor `range` is clamped or passed to hardware on the 384 path was not decoded. libgsl 384 carries an assert string `device->vmmSP_MODE_CNTL.bits.CONSTOOBCHECKDIS==1`, which points at the hardware constant-buffer out-of-bounds check being switched off; not followed further.

### Answer

- 384 (the build on the device): the driver does not do extra bounds handling when the feature is enabled. The feature bit is advertised (default 1) and accepted, and that is all. Shader-side protection must come from the caller (Dawn's own robustness transforms).
- 502c: same for the feature bit; shader-side bounds code can be switched on only globally through the robustness2 setting.

## R3. Foveation (fragment density map) with multiview -- answered

Tool: Ghidra 11.3.2 decompile of vkCreateFramebuffer (384 0xa76d8), vkCreateRenderPass (384 0x9fdf8), the framebuffer virtual at vtable+0x58 (384 0x103640, slot resolved from the relocated vtable 0x1882c0 with tools2/anal2.py), the A5x chip routine (384 0xe51d8, 490 0x8b268, 502c 0x8e120) and the 490/502c framebuffer routines (490 0x6bf38, 502c 0x6e8b8); setting names proved by hashing candidates against the constant in the config parser.

### 384: the test -- MEASURED

In vkCreateFramebuffer, when the render pass has a density-map attachment (render pass +0x34 != 0xffffffff, taken from a chained VkRenderPassFragmentDensityMapCreateInfoEXT, honoured only if the extension word physdev+0x720 is 1):

    if (settings[S 0x1270] == 1  ||  framebuffer.multiviewMode != 3)   -> keep going (next test: "not all binning")
    else                                                               -> "Disabling foveation due to hw multiview enabled without hw multiview foveation"

- "hw multiview enabled" = framebuffer +0x284 == 3. That field is the result of the virtual at vtable+0x58 (0x103640), which returns the render pass's mode (+0x24) unchanged, except that mode 1 with a density-map attachment becomes 1 or 2 depending on a flag of the density-map image. The render pass mode is written in vkCreateRenderPass (0x9ffa4): when the application chains VkRenderPassMultiviewCreateInfo (sType 1000053000, honoured only if the multiview word physdev+0x68c is 1) with a non-zero first view mask, mode = setting S 0x1244; otherwise 0.
- Mode values, from the fallback messages in the same routine: 2 is "repeat subpass" (the subpass is replayed once per view), 3 is hardware multiview (it is also what sets bit 42 of the compiler option word). Mode 1 is the multi-pass render-layout variant.
- S 0x1244 has no entry in the config-file table and no property writer (the config parser and the property routine never address it; apart from the default initialiser the only store is the one in the chip routine). The A5x chip routine sets it to 2 on the common path, for every A5x chip (0xe57e4, no chip test in front of it, single return).
- "hw multiview foveation" = setting S 0x1270. Config-file hash 0xc8e7510b = `HwMultiviewFoveation` (hash-proved, seed 0, case-insensitive). Default 1; the A5x chip routine clears it on the common path (0xe5684); the config file and property routine can set it back (writers 0xb61b4 and 0xbe234, both applied after the chip routine).

### 384: what this means on Adreno 530 -- MEASURED for the conditions, INFERRED for the consequence

- On every A5x chip in 384, multiview render passes run in mode 2 (repeat subpass). Mode 3 cannot be selected by qgl_config or a property. So "hw multiview enabled" is never true on the Go with 384, and this particular message cannot fire there.
- `HwMultiviewFoveation=1` in qgl_config.txt would flip the second condition, but with mode fixed at 2 it has no effect.
- Round 1 already measured that the 384 chip routine keeps VK_EXT_fragment_density_map only on the 540 (chip id 0x40021c); on the 530 there is no density-map attachment at all unless the extension word is forced on by a config line.
- Practical reading: VK_KHR_multiview on 384/A530 is implemented by replaying the subpass per view, not by hardware multiview; foveation is then decided by the other two tests below.

### 384: the other two paths -- MEASURED (conditions), partly INFERRED (naming of fields)

- "Disabling foveation due to not all binning" (0xa9008): density-map attachment present, the first test passed, the framebuffer is not in multi-pass mode (+0x280 == 0), and at least one of the framebuffer's passes (+0xf0 entries of 0x48 bytes at +0xe8) has render mode 0 (direct rendering, no binning). Foveation is kept only if every pass bins.
- "Disabling foveation due to incompatible blt" (0xa8f..): the pass-building helper 0xd01b8 returned -9 while a density-map attachment was selected (+0x29c != -1); the driver clears the selection (+0x298/+0x29c), zeroes the pass array and retries without foveation. Which blit makes the helper return -9 was not decoded.
- When foveation survives, the attachment index is stored at framebuffer+0x29c and +0x298 gets bit 0 of the density-map image view's flags.

### 490 and 502c -- MEASURED

- All three paths still exist, with the text changed to "Disabling fragment density map due to ..." ("not all binning", "hw multiview enabled without hw multiview fdm", "incompatible blt"). The tests have the same shape: `(setting == 1 || mode != 3)`, then the per-pass binning loop (502c tests `mode-1 > 1` per pass), then the -9 retry.
- Multiview mode setting: 490 S 0x12a4, 502c S 0x12c8. Default 3 (hardware multiview). The A5x chip routine sets it to 2 on the common path (490 this+0x1328, 502c this+0x1380). As in 384 there is no config or property writer for it (only four reads in each library).
- "hw multiview fdm" setting: 490 S 0x12d0, 502c S 0x12f4. Config-file hash in 502c 0x85ca5b13 = `HwMultiviewFragmentDensityMap` (hash-proved with the 415+ seed 0x425534b3). Default 1; cleared by the A5x chip routine on the common path (490 this+0x1354, 502c this+0x13ac); config and property writers exist (502c 0x125a54, 0x12fec8; 490 0x12091c, 0x12a85c).
- In addition, in 490 and 502c the chip routine removes VK_EXT_fragment_density_map (and _2) on every A5x chip except the 540 (R4), so on the 530 there is no density-map attachment to disable unless the extension word is forced back on by a config line.

### Can a qgl_config line change it

- The "hw multiview foveation / fdm" condition: yes (`HwMultiviewFoveation` in 384, `HwMultiviewFragmentDensityMap` in 490/502c).
- The "hw multiview enabled" condition: no, in none of the three builds. Getting mode 3 on an A5x chip would need a binary patch of the store in the chip routine (384 0xe57e4 `str w15,[x19,#0x12c8]`), and nothing here shows that the A5x back end of these Vulkan builds implements mode 3.

## R2. LB-3 in 384: descriptor types behind the 0x51 / 0x18 tests, and when the three loops run -- answered, with a correction

Tool: Ghidra 11.3.2 decompile of vkUpdateDescriptorSets (0x9be40), the descriptor write routine (0x106920..0x107288; both sites named earlier, 0x106a08 and 0x1070b8, are inside it) and the descriptor copy routine (0x107288..0x107a50); llvm-objdump for the flush (0xeea90) control flow; table bytes read with tools2/anal2.py.

### Which VkDescriptorType sets which bit of [set+0xf8] -- MEASURED

vkUpdateDescriptorSets translates descriptorType through an 11-entry table at 0x87464 into an internal kind (0..6); 0x106920 switches on that kind and ORs one constant into [set+0xf8]:

| VkDescriptorType | kind | bit(s) OR-ed into [set+0xf8] | in mask 0x51 | in mask 0x18 |
|---|---|---|---|---|
| SAMPLER (0) | 3 | 0x08 | no | yes |
| COMBINED_IMAGE_SAMPLER (1) | 4 | 0x08 and 0x01 | yes | yes |
| SAMPLED_IMAGE (2) | 0 | 0x01 | yes | no |
| STORAGE_IMAGE (3) | 5 | 0x20 | no | no |
| UNIFORM_TEXEL_BUFFER (4) | 0 | 0x01 | yes | no |
| STORAGE_TEXEL_BUFFER (5) | 2 | 0x04 | no | no |
| UNIFORM_BUFFER (6), UNIFORM_BUFFER_DYNAMIC (8) | 1 | 0x02 | no | no |
| STORAGE_BUFFER (7), STORAGE_BUFFER_DYNAMIC (9) | 2 | 0x04 | no | no |
| INPUT_ATTACHMENT (10) | 6 | 0x40 | yes | no |

- The same routine serves vkCmdPushDescriptorSetKHR, both template update calls and one internal caller (0xcbb40); the copy routine 0x107288 ORs the same bits for the copied class (0x01 or 0x40, 0x08, 0x02, 0x04 or 0x20).
- Bit 0x10 is part of both masks but nothing in the library sets it in [set+0xf8] (no `orr #0x10` feeds any of the 53 stores to a +0xf8 field).
- The bits are sticky: they record that a descriptor of that class was ever written into the set object, not what the layout declares.

### What the flush tests -- MEASURED

- flags = base | OR of [set+0xf8] over every non-NULL entry i < cmd[0x130] of the bound-set array (this OR loop, 0xf0770..0xf0788, does test for NULL). It only runs when the descriptor-dirty bit (bit 0 of cmd+0x60) is set. base is 0x26, or 0x66 when a pipeline flag ([..+0x75c]) is set and cmd+0x178 == 1 (dirty bit 4 path); otherwise 0x02/0x24 combinations from dirty bits 1 and 2. Only the 0x66 case contributes a mask bit (0x40).
- Then, 0xf0820..0xf0858:

      if (settings[S 0xd0c] != 9)  skip all three loops          <-- 0xf0828 cmp w11,#9 ; 0xf082c b.ne 0xf0a18
      if (cmd[0x130] == 0)         skip
      a = flags & 0x51 ;  b = flags & 0x18
      a != 0 && b != 0  -> loop 0xf0870   (reads [set+0x444], +0x45c, +0x454, +0x450 of every index, no NULL test)
      a == 0 && b != 0  -> loop 0xf097c   (reads [set+0x450], +0x454)
      a != 0 && b == 0  -> loop 0xf09d4   (reads [set+0x444], +0x45c, +0x454)
      a == 0 && b == 0  -> none

- No other branch enters 0xf0830..0xf0a17 except two that target an unrelated out-of-line block at 0xf08e0/0xf08ec (checked over the whole function).

### Which bound sets run which loop (given the mode test passes)

- Loop 0xf0870: among the sets bound at indices below the last-used layout's set count, at least one has had a COMBINED_IMAGE_SAMPLER written; or one has a SAMPLED_IMAGE / UNIFORM_TEXEL_BUFFER / INPUT_ATTACHMENT and one (the same or another) has a SAMPLER.
- Loop 0xf097c: at least one SAMPLER written, and no SAMPLED_IMAGE, COMBINED_IMAGE_SAMPLER, UNIFORM_TEXEL_BUFFER or INPUT_ATTACHMENT in any bound set.
- Loop 0xf09d4: at least one SAMPLED_IMAGE / UNIFORM_TEXEL_BUFFER / INPUT_ATTACHMENT written, and no SAMPLER or COMBINED_IMAGE_SAMPLER in any bound set.
- Sets holding only uniform/storage buffers, storage images or storage texel buffers run none of them.
- In each case the crash additionally needs a NULL entry at some index below cmd[0x130].

### CORRECTION to latent_bugs.md LB-3: the three loops are behind a mode setting that is off on every A5x chip -- MEASURED

- S 0xd0c is the setting `HwBindlessMode` (config hash 0xe1ae974b with seed 0 in 384, and 0x74e3bb9b with seed 0x425534b3 at the corresponding config entry of 490; the same name satisfies both, so the name is proved). The flush, the compile-option routine and the set-layout code test it against the value 9 in a dozen places.
- 384: default 0, and the A5x chip routine stores 0 again on its common path (0xe5860, this+0xd90). 490: default 15, the A5x chip routine stores 0 (this+0xddc); the 490 copy of the three loops has the same `cmp #9` in front (0x94530).
- So on Adreno 530/540 the three unchecked loops are not executed unless someone puts `HwBindlessMode=9` into qgl_config.txt or the matching property. LB-3 is therefore not a default-configuration crash on the Go or Quest 1, for any application. The round-1 label SUSPICIOUS and the reproducer are withdrawn; the trampoline patch for it is unnecessary.
- Hand scan vs tool: the round-1 hand scan read the loop-selection code but missed the `cmp w11,#9` four instructions earlier; the full-function branch-target check made here is what shows the block has no other entry.

## R7. Lower-confidence latent bugs, and reachability of LB-1..LB-4 -- partly answered

Tool: Ghidra 11.3.2 reference manager (all references to a function, including data references from vtables) and decompiler; relocated vtable contents from tools2/anal2.py; llvm-objdump listings for instruction-level reading. 490 and 502c functions are paired by their identical hashed symbol names (the 502a build used in round 1 is not loaded in Ghidra; 502c is the same source line, later revision).

### Reachability of LB-1..LB-4 in 384 with indirect calls resolved -- MEASURED

- The draw/dispatch flush 0xeea90 has eight direct callers and nothing else: vkCmdDraw, vkCmdDrawIndexed, vkCmdDrawIndirect, vkCmdDrawIndexedIndirect, vkCmdDrawIndirectCountKHR, vkCmdDrawIndexedIndirectCountKHR, vkCmdDispatchIndirect, and the helper 0xc8210 which is called only by vkCmdDispatch, vkCmdDispatchBase and vkCmdDispatchBaseKHR.
- It also sits in the command-buffer vtable (vtable 0x187fc0, slot +0xd8). All ten `ldr xN,[xM,#0xd8]; blr xN` sequences in the library were read: every one loads from `[[obj+0x58]+0x68]`, the GSL function table of the device (the call frees the mapping at obj+0x108), never from a command buffer's vtable. So there is no virtual caller, and no driver-internal draw (clear, blit, resolve) goes through the flush.
- The layout-writing bind helper 0xf4260 (vtable slot +0x108) has three direct callers, vkCmdBindDescriptorSets, vkCmdPushDescriptorSetKHR and vkCmdPushDescriptorSetWithTemplate, and the one other `ldr xN,[xM,#0x108]; blr xN` sequence in the library (0xe3238) again loads from the GSL function table at `[obj+0x68]`, not from a command buffer.
- Result: the entry-point lists of round 1 for LB-1, LB-2 and LB-4 were complete. "Lower bound" no longer applies to them: LB-1/LB-4 are reachable from exactly the ten draw/dispatch entry points above, on the default path (the LB-4 block 0xf0ac0..0xf0f0c is the `HwBindlessMode != 9` branch, the LB-1 block at 0xf0f10 is entered in both modes); LB-2's writers are exactly the two push-descriptor entry points.
- LB-3 is reachable from the same entry points only with `HwBindlessMode == 9`, which no A5x chip has by default (see R2). Withdrawn as a default-configuration bug.

### LB-10 ("lock in the submit path") -- decoded, CORRECTION: it is the GPU SCOPE log writer, not vkQueueSubmit -- MEASURED

- 490 0xd2700 = 502c 0xd70c8 (same hashed name). The routine waits on a condition variable (count at +0x60, condition +0x68, mutex +0x98 of a helper object), then drains a queue, writing each entry with `fprintf(file,"\n%s",...)`, `fflush`, and `atrace_int("GS-%d|%s")`. Its callers (502c 0xd6820, 0xd6aa8, 0xd84c8) are the routines that print "GPU SCOPE: Disabled". It is the worker of the driver's "GPU scope" profiling log.
- The 502 change adds one lock/unlock pair around the removal of the processed queue node (three lock calls instead of two); in 490 and in 384 (counterpart 0x12d848, same "GS-%d|%s" string) the node is unlinked without the mutex.
- Trigger: only when GPU-scope logging is switched on and two threads log at once. INFERRED: it is off in a normal configuration (the enabling setting was not traced; the queue is empty unless entries are produced). It has nothing to do with vkQueueSubmit or presentation. Reclassify LB-10 as BENIGN for normal content.

### LB-14 ("divide guard in image layout") -- decoded as far as the code shape, CORRECTION: not a divide guard -- MEASURED

- 415b 0x11fd98..0x11fdc0: `w14 = f(format) * w26 - 1; cmp w14,#0x3f; b.hi default; ldrb w12,[table,x14]; br` is the range check of a 64-entry jump table, i.e. a `switch` on (per-format size from 0x9b3a0) x (w26), executed only when w27 == 2. The other `b.hi` sites are 64-bit bit-mask tests on (format id - base). These are compiler-generated; none protects a division. In addition, AArch64 UDIV returns 0 for a zero divisor and does not trap, so no divide in this routine can fault.
- What changed in 415b is therefore which constants the switch selects for some formats (the new cases name internal format ids 0x224, 0x227, 0x228) -- a layout/alignment behaviour change, not a crash fix. INFERRED: ids above 0x1f5 are the vendor/YUV block of the internal format numbering, so ordinary RGBA/depth content is not affected. Which Vulkan formats map to those ids, and the visible effect, remain UNDECODED (415/415b are not loaded in Ghidra and the 384 counterpart was not matched).
- Reclassify LB-14 from NOT DECODED to "behaviour change, no crash path found".

### LB-9 (copy/blit helper null checks) -- partly decoded -- MEASURED for the code, INFERRED for the trigger

- 502c 0x62230 (490 0x5f9c0; 384 0xc5320), called directly by vkCmdBlitImage, vkCmdCopyBuffer, vkCmdCopyBufferToImage, vkCmdCopyImage (four sites), vkCmdCopyImageToBuffer and vkCmdUpdateBuffer, and by nothing else (384 reference list).
- The two checks added in 502 (502c 0x63a00 `cbz x3` and 0x63b10 `cbz x8`) sit in the code that computes the CPU address of the source and of the destination image subresource for a region whose record has flag bit 5 (+0xec): `host = [[mem+0x108]+8]`; if that is NULL the driver calls the memory object's map routine (0xdb6a8) and reloads; 502 adds "if it is still NULL, store a NULL address" instead of storing `NULL + offsets`.
- 384 has neither the lazy map call nor the check at the corresponding place (0xc7c14..0xc7c58 and 0xc7c98..): it uses base 0 when the memory object has no CPU mapping and stores `offset + 0` as the address. The outer NULL tests that 415b added (`madd; cbz`) are already present in 384 at 0xc7bf4 and 0xc7c74.
- API-level trigger, as far as decoded: one of the six commands above on an image region that takes the CPU-address path, while the image's memory has no CPU mapping and mapping it fails or was never done. INFERRED candidates: mmap failure from address-space exhaustion in a 32-bit process, or imported memory that cannot be mapped. Which regions get flag bit 5, and whether the stored address is dereferenced on the CPU in 384, remain UNDECODED; for that reason no reproducer is given.

### LB-11 (per-command-buffer tables reset on re-record) -- partly decoded, producer UNDECODED

- 490 0x5bf00 = 502c 0x5e690 (same hashed name) is the command-buffer reset. In 502c it additionally does, for the two pointers at cmd+0x260 and cmd+0x268 when non-NULL: `p->qword0 = 0; p->dword8 = 0; p->dwordC &= 0xfffff800`. The destructor 0x5ddb8 frees both. So they are two optional, lazily allocated per-command-buffer objects whose "used" header is now cleared on reset.
- Not found: the code that allocates and fills them. No function in the 502c corpus stores to or takes the address of those two fields with a recognisable constant (searched the decompiler output and the listing for +0x260/+0x268 as immediate, as register index and as element 0x4c/0x4d), so the recording command that uses them, and the effect of a stale header in 490, are not known. 384's command buffer has a different layout and no counterpart was identified.
- Remains: "re-recording a command buffer after it used an unidentified optional feature". No API-level trigger can be named.


## Tool notes

- Disassembler: Ghidra 11.3.2 PUBLIC, headless (`analyzeHeadless`), OpenJDK 21, static import and analysis only. One project per binary under work/tools3/ (p384 = 512.384 vulkan.msm8996.so, p490 = 512.490 vulkan.adreno.so, p502 = 512.502 3b5766d vulkan.adreno.so). Nothing from any blob was executed or loaded.
- The first imports did not finish: Ghidra's "Decompiler Switch Analysis" ran for more than 50 minutes on these binaries (20 kB functions with hundreds of jump tables). I stopped my own Ghidra processes and re-imported with that analyzer and the parameter/stack analyzers switched off (30 s per binary). Jump tables were then supplied from my own decoder (`tools3/jt.py`, pattern `adr; ldrb/ldrh [table,idx]; add; br`) and written into the Ghidra database as jump-table overrides (`tools3/applyjt.py`): 749 tables in 384, 897 in 490, 913 in 502c, no failures. So switch targets in the decompiler output come from my decoder, not from Ghidra's own recovery.
- Relocations: Ghidra 11.3.2 applied the APS2-packed and RELR relocations of the 490/502 blobs by itself (GOT and vtable slots are labelled with their targets). This was cross-checked against my own decoder (`tools2/anal2.py`, `relptr` map); the two agree on every slot used in this document (GSL function table, vtables 0x187fc0 and 0x1882c0 in 384, the extension tables).
- Whole-program decompile corpora, used with grep instead of interactive browsing: `work/tools3/out/dec_384.c` (1,207 functions, none failed), `work/tools3/out/dec_490.c` (1,324, none failed), `work/tools3/out/dec_502.c` (1,343 decompiled, one failed: the property routine 0x12bea0, which was read from the listing instead). Function coverage against .eh_frame for 502c: 1,344 of 1,347.
- Function names in 490/502 are hashed tokens that stay identical between builds for the same source function; they were used to pair 490 with 502c functions (R1, R4, R7).
- Listing-based work: R8 and R5 (libgsl keeps its symbols; the settings code was read in llvm-objdump listings with `tools2/` scripts), and every instruction-level statement in R2, R3, R6 and R7 was checked in the llvm-objdump listing after the decompiler pointed to it.
- Where the hand scan of round 1 and the tool disagree:
  - LB-3: the hand scan missed the `HwBindlessMode == 9` test in front of the three loops (R2). The tool-assisted whole-function branch check shows the block has no other entry.
  - LB-10 and LB-14: the hand scan named the routines by guess ("submit path", "divide guard"); the decompiler shows a log-writer worker and a jump-table range check (R7).
  - Settings paths: the hand scan counted three qgl_config.txt directories; there are two, the third string is the profiler-layer directory (R5).
  - R1: the hand scan found no direct callers of the three sparse wrappers; the reference manager shows they are installed in the GSL function table and gives the three call sites. Both agree that there is no direct call.
- Setting names proved by hash in this round (hash `h = c ^ rotl(h,5)` over the lower-cased name; seed 0 in 384, 0x425534b3 from 415 on): `HwMultiviewFoveation` (384, 0xc8e7510b), `HwMultiviewFragmentDensityMap` (502c, 0x85ca5b13), `HwBindlessMode` (384 0xe1ae974b and 490 0x74e3bb9b), `DebugProcess` (R5).
