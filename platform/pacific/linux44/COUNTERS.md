# CPU, page fault and A530 counters in the temporary Android 14 guest

Use a separate profiling run. Each task attachment, fault sample and GPU
counter request can change the deadlines being measured. Run the same build
without these diagnostics to measure normal presentation. Keep the logs
private. They include process IDs and thread names.

## Build and run

Build beside the [RAM lab](LAB.md) files. Set `KERNEL` to the prepared
Marlin source root and `CC25` to the NDK arm64 API 25 compiler.

```sh
./build-pacific-counters.sh "$OUT/pacific-counters"
PACIFIC_LM=1 ./build-pacific-counters.sh "$OUT/pacific-memory-counters"
python3 -B test_collector.py
python3 -B test_pmu.py
```

The two builds use the same ten shader processor counter slots. The
default includes texture stalls, texture instructions, full/half ALU
instructions and instruction cache activity. Set `PACIFIC_LM=1` for a
separate run using local/global memory load and store instructions
and channel 0/1 local-memory requests instead. Both sets include
shader busy cycles, GPR reads and writes, and local-memory bank conflicts.

An independent diagnostic option `PACIFIC_KEEP=1` holds the first
Home sample's A530 KGSL descriptor and up to 26 countable references.
Start with `home` to use it. This reserves slots between samples so later
GET requests reference the same selectors. The driver can otherwise
program selectors via the GPU command processor during active rendering.
It does not lock the clock or prevent idle power management. The watcher
releases these references after Cinema, 50 seconds without another
sample, or its request limit. Use only in the temporary guest. CPU
attachments and ring mappings still end after each sample. This variant
also reserves eight data pages per minor fault ring on Cinema threads
and the ART JIT pool to handle concentrated startup faults.

Package the static executable as a trusted, immutable RAM guest input.
It uses the lab's `getrandom` adapter. The static NDK r30 libc otherwise
expects a newer kernel's `MADV_WIPEONFORK` support.

On the temporary guest only, enable the driver's
`/sys/class/kgsl/kgsl-3d0/perfcounter` boolean once **before graphics
startup**. The Marlin driver's `_perfcounter_store` requests a GPU power
cycle. Changing it during rendering invalidates timing. Without this flag,
the driver's GET ioctl can succeed while READ returns EPERM. The collector
never changes the flag. Leave other GPU state and performance policy alone.
A reboot discards these temporary kernel settings.

Start `pacific-counters --watch 8` as a trusted child before dropping to
the shell user. Capture stdout in a pre-opened private regular file.
Close unrelated descriptors. Never run a user-supplied binary or script
as this child. The kernel normally restricts cross-UID `perf_event_open`.
The shell can still measure process fault counts. One-shot invocation is
`pacific-counters 8 vulkan` in the prepared lab environment.

Once a foreground client is active, the ordinary guest shell can request
a sample. Use one of `vulkan`, `gles`, `dawn`, `home` or `cinema`.

```sh
echo vulkan > /data/local/tmp/pmu-request
```

The watcher accepts a single-link regular file owned by UID 2000. It
checks the token against fixed names, consumes it, and samples the
selected client, SurfaceFlinger and the hardware composer for 8 seconds.
Wait for `PMU end` before requesting another sample. The limit is
24 requests, with 1–20 seconds per capture. The helper exits with the
guest. Copy its stdout out before the guest goes away.

```sh
python3 -B pmu_report.py "$OUT/counters"
python3 -B pmu_report.py --json "$OUT/counters" > "$OUT/pmu.json"
```

## Interpret the results

* The `PMU timing` first and last timestamps are monotonic nanoseconds.
  The CPU baseline and final reads span the enclosing start and stop.
  Read process `minflt` and `majflt` deltas per second, including threads
  created during the interval. A minor fault can reflect a warm mapping,
  copy-on-write or first touch. It does not imply disk I/O.
* The optional evidence for individual faults comes from per-task Linux
  software perf rings. Each event includes PID, TID, CPU, monotonic time
  and minor or major classification. No program counter, fault address or
  memory contents are requested. Group by timestamp, since ring order
  follows TID. Only threads attached at the start have a ring. Watch for
  setup failures, lost or throttled samples, the 8,192-record cap and
  a mismatch with the process totals. Boundary reads occur consecutively.
  Keep both counts if they differ.
* Hardware samples cover the attached tasks' user mode. Each event gives
  raw count / running ns / enabled ns. The report scales each task by
  enabled / running and then adds them. `coverage` is total running time
  divided by total enabled time. The count is an estimate under
  multiplexing. Check `n`, the number of reporting tasks, and the errors.
  If a counter is absent for a task reporting other events or user CPU
  time, look under `partial_cpu` for the subtotal from other tasks.
  A task asleep for the whole capture can have zero running time and no
  count. The cap is 144 attached tasks across the three processes.
* The Marlin Kryo driver maps generic PMUv3 hardware and cache events.
  Branch mispredictions and BPU accesses use events 0x10 and 0x12.
  Use BPU accesses as a prediction count only. The architectural
  L1I refill request uses 0x01 because this driver's generic cache map
  omits the L1I alias. Raw event availability depends on the core.
  Never infer a miss rate with an absent or zero denominator.
* KGSL events are GPU-wide, including composition. The collector checks
  for an A530 and requests only fixed countables, then releases them.
  The IDs follow Marlin's `include/uapi/linux/msm_kgsl.h` and the
  [Freedreno A5xx register database](https://gitlab.freedesktop.org/mesa/mesa/-/blob/main/src/freedreno/registers/adreno/a5xx.xml).
  Analyze TP L1 misses, SP instruction cache, UCHE traffic, shader
  instructions, raster tiles, CCU GMEM accesses, register reads/writes
  and local-memory bank conflicts independently. These cannot count
  compiler register spills or physical SRAM overflow. Inspect shader
  disassembly or vendor compiler diagnostics to attribute spills.
  Failed reads suppress the totals. A non-monotonic counter is omitted.

### Counter checks and display correlation

The reporting tool quarantines reversed request/subset relationships
and pairs of counters within the same A530 block that stay within 0.1%
of each other on every tick, with at least three ticks of 1,000 events
or more. Look for `gpu_lockstep`, `gpu_order` and the `suspect_gpu`
dictionary. This heuristic catches implausibly similar activity across
distinct selectors. It can also catch valid coincidences. An unflagged
reading alone does not validate a selector.

To check temporal overlap, put a `timeline-vulkan`, `timeline-gles` or
`timeline-dawn` file next to the PMU log in the same run directory.
Each must identify the exact layer once with `LAYER=<name>` and contain
successive overlapping `dumpsys SurfaceFlinger --latency` dumps between
lines `SF_BEGIN` and `SF_END`. Include the refresh period heading in
each dump. Sample frequently enough for those ring buffers to overlap.
The dumps themselves cost CPU time and can fault. Run a separate
uninstrumented test before making a performance claim.

```sh
python3 -B pmu_slots.py "$OUT/counters"
python3 -B pmu_slots.py --json "$OUT/counters" > "$OUT/slots.json"
```

This diagnostic covers the three continuously rendering demos. The
launcher and movie player have different presentation cadence. The
join checks fault counts and timing coverage, removes duplicate
surface rows by desired timestamp and verifies monotonic presentations.
It estimates the refresh count in each gap by rounding the interval
in units of 13.9038 ms, as measured on this Go. For a gap spanning
multiple periods, interpolate the skipped slots between the observed
presentations. Omit the first three periods to give every comparison
the same history. Count refreshes with at least one recorded fault
during the prior 3 ms, and separately for each preceding full period.
The JSON gives each process and their union. Treat interpolation as
an estimate, and overlap as an association only. This check does not
measure actual panel scanout or establish causality.
