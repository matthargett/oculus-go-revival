# Why Prism Vulkan raises more CPU page faults on the Go

On a 4.4.302-pacific RAM guest with Android 14, trial 179 measured
**5,489 Vulkan, 1,731 GLES and 1,738 Dawn minor faults** in separate
eight-second process windows. ART Profile Saver contributed 1,040,
1,043 and 1,043 respectively. The Vulkan scene and warp threads had
2,679 and 1,724 minor faults, with zero major faults on both.

## Where they came from

1. Sample CPU page faults with the current user instruction pointer,
   AArch64 link register (x30), fault address, TID and monotonic time.
   Check the perf ring loss and throttle counts. Both were zero here.
   In the RAM guest convert each address to a file offset from a private
   process maps snapshot. Add the mapping file offset to the distance
   from its start. Snapshots can miss later mappings or reused addresses.
2. Compare the **matching arm64** runtime APEX libc and vendor driver
   locally. Use llvm-readelf -n -l to check build IDs and PT_LOAD ranges.
   Translate each executable file offset to a virtual address by adding
   p_vaddr minus p_offset. In these two executable segments that difference
   was zero. With llvm-objdump -d, check the instruction at the PC and
   the call four bytes before the return address.
3. On this build, libc.so (build ID 669da22b01595575718e14b7dfafa5c9)
   offset 0x53008 is memset+0x88, the opening vector store on its large
   fill path. The return site in vulkan.msm8996.so (build ID
   6d49c7cf2544f53b9dba66b054c11668) at 0x11dddc follows a call to
   memset with a zero fill value. The calling routine is private and
   stripped. The nearest exported Vulkan name cannot identify it.
4. That pair accounts for 4,395 minor faults, 2,673 on the scene
   thread and 1,722 on the warp thread. The snapshot matched 4,046
   destination pages to kgsl-3d0 and left 349 unknown. Of the 5,489
   Vulkan process faults, 80% came from this one CPU call site.
5. A subsequent trace of kgsl_mem_mmap recorded 828 scene and 540
   compositor mappings, all 4,096 bytes with flags 0x100c2000, across
   only 41 distinct virtual addresses. The trace and perf windows do
   not overlap. These are independent counts, not event pairs.

On this 4.4 tree, KGSL_CACHEMODE_MASK (0x0c000000) selects mode 0,
write-combine, for these mappings. The mmap path in
drivers/gpu/msm/kgsl.c preinstalls pages only for write-back or
write-through. The lazy page handler kgsl_page_alloc_vmfault in
drivers/gpu/msm/kgsl_sharedmem.c supplies an existing page on demand.
The measurements fit repeated CPU first touches of newly mapped
command storage during recording. They do not measure disk reads, GPU
page faults, shader register spills or a 4 KiB memory leak per event.

## Which API operations to change

The per-thread phase probe reported these minor faults over all valid
64-iteration windows after warmup. This covers more time than the perf
sample. Divide each count by the iteration column.

| Producer | Iterations | Begin command buffer | Begin render passes combined | End command buffer |
| --- | ---: | ---: | ---: | ---: |
| Scene | 448 | 448 | 3,137 | 449 |
| Warp | 896 | 896 | 896 | 897 |

The repeating pattern is approximately 9 per scene and 3 per warp.
At 37 scenes and 72 warps per second that predicts 4,392 in eight
seconds. The measured call-site count was 4,395. Draw, submit, reset
and push-constant intervals each recorded zero. The probe adds CPU
work, so timing comparisons need a separate control without it.

The targeted experiment is to retain executable command buffers and
update only per-submission uniform data. Wait on the slot fence before
reuse. Check both eyes on a binding change, use separate warp entries
per destination and invalidate recordings when resources are replaced.
Measure retained memory, cadence and image integrity alongside fault
counts. Keep all binaries, calibration data and raw captures private.

## Why GLES and Dawn differed

Both comparison apps used the GL compositor. Dawn reported imported
EGLImages and GL_OVR_multiview2. Their independent 2.5 s trace windows
showed 92 and 105 mappings of 16 KiB command storage on the warp
thread respectively. Their producers made only one and two 256 KiB
mappings respectively. This contrasts with the Vulkan process making
1,368 separate 4 KiB mappings in the same trace duration. A mapping
can incur faults on several pages and the trace is separate from the
perf window, so these counts need not correspond one-to-one.

## Confirm the pattern without phase instrumentation

Use the same CLOCK_MONOTONIC time base for XR_HISTORY and the perf
stream. Select the call site and TID. Count warp-thread events between
warp begin and swap completion. Count scene-thread events between
successive distinct source publications, dropping skipped source IDs.
Exclude edge intervals that extend outside the observed events. The
optional host check accepts a private counters file and the Vulkan log.

```sh
python3 -B test_attribution.py
python3 -B attribution.py "$TRIAL/counters" "$TRIAL/vulkan.log"
```

Trial 181 removed the native per-API probes. All 573 complete warp
intervals had exactly three events and all 294 complete scene intervals
had exactly nine. The probe run independently gave 572 out of 572
and 295 out of 295. On 181 the median, p95 and maximum elapsed time
between the first and last events were 0.632, 1.656 and 4.345 ms for
warp and 0.580, 1.404 and 2.834 ms for the scene. These spans include
the code running between faults. They cannot isolate fault service time.

In the 181 sampling period, 18 matched SurfaceFlinger transitions after
a presentation gap and 537 ordinary transitions had the same three
warp events. The median pose-sample to ready-fence interval was
20.132 ms after gaps versus 12.944 ms otherwise. Fault counts alone
do not explain the missed presentations.
