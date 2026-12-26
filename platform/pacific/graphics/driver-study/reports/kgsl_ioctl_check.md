# KGSL ioctl compatibility of the newer driver sets with the Go kernel

Static check only. Nothing was run on a device.

## Method

1. The ioctl command words the Go kernel accepts were computed by compiling
   a small program against the kernel tree's `include/uapi/linux/msm_kgsl.h`
   and printing every `IOCTL_KGSL_*` named in `drivers/gpu/msm/kgsl_ioctl.c`
   and `adreno_ioctl.c`. The result is `kgsl_kernel_ioctls.txt` (48 words).
   The kernel tree is the one `platform/pacific/linux44/prepare.py`
   produces. The host is LP64, as is arm64, so the structure sizes match.
2. `tools2/kgsl_ioctl_match.py` collects every 32-bit constant with ioctl
   type byte 0x09 from a `libgsl.so` and compares the whole word (number,
   size and direction) with the kernel list.

## Result

| libgsl from | ioctl words | exact match with kernel | not in kernel |
|---|---|---|---|
| 512.384 (on the Go now) | 42 | 40 | 0x4100090d, 0x40080925 |
| 512.490 (Pixel 2, Android 11) | 47 | 46 | 0x40080925 |
| 512.502 (Oct 2020 build) | 47 | 46 | 0x40080925 |
| 512.502 (Fairphone 3 build) | 47 | 46 | 0x40080925 |

- Every ioctl the 490 and 502 libraries add over 384 exists in the kernel
  with the same structure size and direction. That includes the six sparse
  memory ioctls, numbers 0x50 to 0x55.
- The one unmatched word, 0x40080925, is also in the 384 library that runs
  on the Go today, so it is not a new requirement.

## Sparse memory is present but switched off

The kernel has the six sparse ioctls in its table, but each handler in
`drivers/gpu/msm/kgsl.c` starts with:

```c
if (!(device->flags & KGSL_FLAG_SPARSE))
	return -ENOTSUPP;
```

Nothing in the tree sets that flag and `kgsl_device_platform_probe()`
clears it. So on this kernel every sparse call fails with `ENOTSUPP`.

### Why it is off

The check and the flag were added by one Qualcomm change, "msm: kgsl:
Disable deprecated ioctls" (Change-Id
`I5a4c78ec96fad4cda29a61d090e8bfb798123e3f`, written 9 September 2019,
merged into msm-4.4 on 25 September 2019). Its message says only that the
sparse ioctls are deprecated.

The Android security bulletin of March 2020 lists CVE-2019-14072
(QC-CR#2509391, Graphics, rated High) and links msm-4.4 commit
`1819c4b207f7bcdfff75fff5a629f8766c296fbd` as its fix. That commit is the
same change, with the same Change-Id. The CVE text: a freed object is
dereferenced "because of race condition between sparse free and sparse
bind ioctls which access the same physical entry".

So the fix for that use-after-free was to switch the feature off. The race
itself was not repaired. Setting the flag again would expose it to every
process that can open the GPU device.

### Where it is on

Nowhere in the trees checked. Read from the listed branches on
26 December 2026:

| Kernel | Tree | Sparse code | State |
|---|---|---|---|
| 3.18.31 | Oculus Go stock source | none | never present |
| 4.4.205 | Oculus Quest stock source | present | off, same change |
| 4.4.302 | LineageOS marlin, wahoo, msm8996 and msm8998 trees | present | off |
| 4.9.337 | LineageOS sdm845 and sdm632 trees | present | off |
| 4.14 | LineageOS sm8150 trees | present | off |
| 4.19.325 | LineageOS sm8250 and sdm660 trees | present | off |
| 5.4 | LineageOS sm8350 trees | removed from `kgsl.c`; the table entries and the header remain | gone |
| 5.10 | LineageOS sm8450 trees | replaced by virtual buffer objects (`KGSL_MEMFLAGS_VBO`, `IOCTL_KGSL_GPUMEM_BIND_RANGES`) | different interface |

The state follows the kernel generation, not the Android release. The 5xx
drivers use the old interface only.

### No hardware dependency, and nothing later to backport

- The handlers reserve a GPU address range, map one placeholder page
  across it, and remap pages on bind. Bind commands pass through the
  dispatcher queue for ordering only. No handler tests a chip id or a GPU
  feature bit.
- The sparse functions in this tree were compared with the same functions
  in the 4.14 and 4.19 trees above. The differences are a renamed copy
  helper, memory statistics calls, a shared initialiser and a deferred
  release on free. No later change reworks fragmentation or memory use.
  The fixes of 2017 and 2018 (overflow checks, bind lock, double-free
  guard) are already in this tree.

### What the 502 driver does with it

The 502 Vulkan driver imports the three library entry points that issue
these calls (`gsl_memory_phys_alloc_pure`, `gsl_memory_virt_alloc_pure`,
`gsl_memory_bind`). They sit in a function table, which is why no direct
caller exists. With the calls through that table resolved
(`reports/recheck.md`, item R1), each has exactly one use:

- The virtual-range allocation is reached only from `vkCreateBuffer` and
  `vkCreateImage` with a sparse create flag.
- The physical allocation is reached only through two extra memory types,
  which exist only when the driver's `sparseBinding` setting is 1.
- The bind is reached only from `vkQueueBindSparse`.

None is reached at instance or device creation or in non-sparse use. The
sparse feature bits are plain settings that default to 0; there is no chip
test and no kernel probe. If a settings line turned them on, the driver
would report sparse binding and every sparse buffer or image creation
would then fail on this kernel with `VK_ERROR_INITIALIZATION_FAILED`;
`libgsl` maps the kernel error to a return code and nothing is
dereferenced. Build 490 is the same. In build 384 the `libgsl` sparse
routines are stubs that issue no ioctl.

The one command word missing from the kernel, `0x40080925`, is built only
in `gsl_context_setbinbaseoffset` and one branch of
`ioctl_kgsl_device_setproperty`. Neither has a caller in `libgsl`, and no
library in the driver sets held here imports them (item R8).

Not covered: KGSL property ids and behavioural differences. This check
compares ioctl command words only.
