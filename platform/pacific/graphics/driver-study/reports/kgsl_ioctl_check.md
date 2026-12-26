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

Nothing in the tree sets that flag. `kgsl_device_platform_probe()` clears
it, under the comment "Disable the sparse ioctl invocation as they are not
used". The Adreno 530 and 540 entries in `adreno-gpulist.h` carry no
sparse feature bit either. So on this kernel every sparse call fails with
`ENOTSUPP`.

The 502 Vulkan driver imports the three library entry points that issue
these calls (`gsl_memory_phys_alloc_pure`, `gsl_memory_virt_alloc_pure`,
`gsl_memory_bind`). Its three wrappers around them are reached only
through function pointers, so their callers were not determined. The
driver exports `vkQueueBindSparse` and the sparse query functions.

Not determined:

- Whether the 502 driver calls a sparse allocation during start-up or only
  when an application uses sparse binding.
- KGSL property ids and behavioural differences. This check compares
  ioctl command words only.
