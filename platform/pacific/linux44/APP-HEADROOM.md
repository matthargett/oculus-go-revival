# Verify a small anonymous working set in the RAM lab

The [memory reporter](MEMORY.md) includes reclaimable pages in the
kernel estimate. This shell probe attempts a separate short-lived
200 MiB allocation. Run one invocation per mapping type, after timing
and readback.
Keep the same foreground app and cached processes for comparisons.

Compile with the arm64 NDK compiler used by the framework lab and keep
the executable private. Use the authorized temporary USB transport and
run within the normal return deadline. No root or new service is needed.

```sh
"$CC" -std=gnu11 -O2 -mcpu=kryo -Werror -Wall -Wextra \
    app-headroom.c -o "$PRIVATE/app-headroom"
test "$(adb -s PACIFICRAM shell uname -r | tr -d '\r')" = 4.4.302-pacific || exit 1
test "$(adb -s PACIFICRAM shell id -u | tr -d '\r')" = 2000 || exit 1
adb -s PACIFICRAM push -Z "$PRIVATE/app-headroom" /data/local/tmp/
adb -s PACIFICRAM shell 'chmod 0555 /data/local/tmp/app-headroom &&
    /data/local/tmp/app-headroom --touch-200-mib'
```

The probe requires shell UID, Pacific 4.4.302, tmpfs data, 4 KiB pages,
uptime under 288 seconds and no swap. It refuses to start with less
than 150 MiB of anonymous memory already in use, 1 GiB available or
232 MiB of free non-CMA pages. These are conservative test guards.
Insufficient reserve returns exit code 4. A four-second alarm limits
runtime, and the loop checks time and pressure between 8 MiB batches.
If there is insufficient reserve, keep the refusal in the results.

The probe writes a different nonzero word on each of 51,200 pages,
uses `mincore` to check residency, reads back the words and unmaps
the whole range. PASS requires all pages resident and matching, no
swap, and unchanged system direct-reclaim and compaction stall counts.
Per-process fault deltas come from `getrusage`. The allocation itself
causes minor faults. The system counters include unrelated tasks.

Report both the 200 MiB page-touch time and the longest 8 MiB batch.
Total time includes sampling and the readback through the resident
snapshot. This verifies a short anonymous allocation. It excludes
graphics memory, texture decode, app-specific limits and future
page-ins under sustained pressure. It does not prove that a single
application can use all of MemAvailable.

The free-page check controls admission only. For a private mapping on
the tested 4.4 kernel,
`mm/memory.c` asks for a movable zeroed page on the first anonymous write.
With CMA enabled, `include/linux/highmem.h` adds `__GFP_CMA` and the order-zero
path in `mm/page_alloc.c` tries the CMA list first. The anonymous pages
can therefore consume the remaining free CMA pool even when other pages
are available. Check `cma_kib` before, during and after. Free CMA can
recover when these pages move or are unmapped. A low reading alone
does not establish a failed graphics allocation.

Two separate post-Vulkan probes with private mappings passed. Free CMA
was 26,868 → 0 → 26,372 KiB and 27,232 → 48 → 27,080 KiB before, during
and after those allocations. Each recorded 51,200 minor faults and
zero major faults. Neither probe overlapped the timed rendering window.

## Shared anonymous control

Use `--shared-200-mib` in place of `--touch-200-mib` in a separate process
to exercise `MAP_SHARED | MAP_ANONYMOUS`. Each invocation allocates exactly
one range. There is no named file or second process sharing this mapping.
Check the `shmem_kib` delta and the free CMA pool in addition to residency.
The same admission checks apply to each invocation. Wait for the first
process to exit and check its release counters before running a second.

The 4.4 shared path uses `shmem_zero_setup` and the inode mapping flags.
This can change placement, memory accounting and cost per fault. It is a
controlled measurement of the two allocation paths. Changing flags on
an application heap could also change behavior across fork.

In run 177, separate single-mode probes ran in order after Vulkan timing.
Each verified 51,200 resident pages with zero major faults, direct reclaim,
compaction stalls or swap activity. Free CMA in KiB before, during and
after was 25,248 → 0 → 25,372 for private pages and 25,448 → 25,324 →
25,324 for the shared mapping. Touching pages took 172 ms and 256 ms
respectively. The shared path preserved the free pool in this sample
but took longer to populate. Test pools during loading and remeasure
with the intended graphics workload before choosing a mapping.
