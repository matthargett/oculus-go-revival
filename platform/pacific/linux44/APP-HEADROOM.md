# Verify a small anonymous working set in the RAM lab

The [memory reporter](MEMORY.md) includes reclaimable pages in the
kernel estimate. This shell probe attempts a separate short-lived
200 MiB allocation. Run it once, after finishing timing and readback.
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
