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
PACIFIC_KEEP=1 PACIFIC_LM=1 ./build-pacific-counters.sh "$OUT/pacific-memory-counters"
python3 -B test_collector.py
python3 -B test_pmu.py
python3 -B test_display_profile.py
```

The two builds use the same ten shader processor counter slots. The
default includes texture stalls, texture instructions, full/half ALU
instructions and instruction cache activity. Set `PACIFIC_LM=1` for a
separate run using local/global memory load and store instructions
and channel 0/1 local-memory requests instead. Both sets include
shader busy cycles, GPR reads and writes, and local-memory bank conflicts.

An independent diagnostic option `PACIFIC_KEEP=1` holds the first
Home sample's A530 KGSL descriptor and up to 26 countable references (32 in tile mode).
Start with `home` to use it. This reserves slots between samples so later
GET requests reference the same selectors. The driver can otherwise
program selectors via the GPU command processor during active rendering.
It does not lock the clock or prevent idle power management. The watcher
releases these references after Cinema, 50 seconds without another
sample by default, or its request limit. For longer intervals see the
[tile-counter procedure](TILE-COUNTERS.md). Use only in the temporary guest. CPU
attachments and ring mappings still end after each sample. This variant
also reserves eight data pages per minor fault ring on Cinema threads
and the ART JIT pool to handle concentrated startup faults.

## Opt-in display harness

Use the [activities profile](STAGE-FRAMEWORK.md) with all its normal
services, compositor and GPU inputs. Add `--profile-display HELPER` to the
`lineage_lab.py` build. HELPER must match a pinned static build made
with Android NDK 30.0.16248370. Pass the physical path, for example
`/private/tmp/...` on macOS. The builder rejects symbolic links in all
components, multiple hard links and unrecognized binaries. It copies the
verified bytes directly into the ramdisk. There is no pin override.

| Settings | Bytes | SHA-256 |
| --- | ---: | --- |
| Default | 902216 | `e892b57f24c284a24c2f5fc414176a97711b0b013e63566d495817610cd57793` |
| Both options | 903400 | `2b4ab9b0283a0c65aacf41f320a92ce8544717e01309c47df56c77c6d4ae0b4d` |

The helper uses the lab's `getrandom` adapter. The static NDK r30 libc
otherwise expects a newer kernel's `MADV_WIPEONFORK` support. Use a
disposable RAM boot with a trusted, authenticated workstation. A profile
failure can prevent the framework from starting. The normal RAM return
guard remains in place.

The launcher checks the root-owned payload again and enables
`/sys/class/kgsl/kgsl-3d0/perfcounter` before graphics startup. This
global setting can briefly power-cycle the GPU. The driver can return
success on GET but EPERM on READ if the setting stays off. The helper
runs as root with fixed arguments `--watch 8` for restricted cross-UID
perf access. The kernel's perf access policy stays unchanged.

The separate trace observer uses tracefs in the private mount namespace.
The kernel trace buffer and events are still global to this boot.
Graphics tracing uses Android tag 2 and a marker writable by root and
the system group. The fixed event list covers MDSS, KGSL and direct
reclaim. Boot settings go away at reboot. Keep logs private because
kernel events can contain process names, addresses and application data.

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

Request a trace in a separate window via the same shell.

```sh
touch /data/local/tmp/pacific-trace
```

The trigger must be an empty single-link regular file owned by UID
2000. There is no command payload. The observer consumes each trigger,
records 2.5 s into a 2 MiB ring per CPU, then copies at most 24 MiB of
text. It accepts eight requests. Check for a `finished` line in
`/data/pacific-profile/trace-log` and compare entries written with
entries in the saved trace. Reject truncated traces. The directory
holds `trace1` through `trace8`, `trace-log` and the PMU output
`counters` as root-owned, shell-readable files on tmpfs. Transfer them
before the guest reboots. The trace and its saved copies consume RAM.

For an optional paired trial, see the [SurfaceFlinger scheduling
comparison](PROFILE-SF-FIFO.md). Choose between measuring the effect of
FIFO 2 or comparing CPU placement while holding FIFO 2 constant.

The private trial on a Go used these binaries and a prototype observer.
Runs 172 and 173 used the default selector set. Run 174 held 25 of 26
selectors and reported all 25 released without error. The local-memory
bank conflict event was busy. All five trace requests completed on each
of those runs. The stricter packaging and runtime checks in this harness
require their own device verification.

## Optional app fault sites

Use a private RAM guest. This probe leaves the perf access policy in
place. It changes sampling cost and memory use. Build either the standalone
profile or the held [slot audit](GPU-SLOTS.md) with forward slot order.

```sh
PACIFIC_FAULT_SITES=1 ./build-pacific-counters.sh "$OUT/sites"
PACIFIC_FAULT_SITES=1 PACIFIC_KEEP=1 PACIFIC_LM=1 PACIFIC_GPU_AUDIT=1 \
  ./build-pacific-counters.sh "$OUT/held-sites"
python3 -B -m unittest test_fault_sites test_pmu test_display_profile
```

Pass the resulting helper to the same `--profile-display` harness. Run
`pmu_report.py --json` on its output. Only the selected application gets
IP, fault address and user x30 sampling. SurfaceFlinger and the hardware
composer keep the original format. The helper doubles app ring data
pages and allows 12,288 records per capture.

The probe takes one snapshot of up to 8,192 app mappings before sampling.
For user faults, `pc` and `lr` are known executable basenames with
hexadecimal file offsets or `unknown`. Only 64-bit samples provide LR.
The `area` field gives a mapping class, such as `kgsl-3d0`, without a
mapping offset. No virtual addresses or paths are printed by this probe.
Keep logs private. A map can change or be reused. LR is a return-site
clue, not a call stack. Match the exact ELF build ID and translate file
offsets through its load segments before checking instructions.

## Interpret the results

* The `PMU timing` first and last timestamps are monotonic nanoseconds.
  The CPU baseline and final reads span the enclosing start and stop.
  Read process `minflt` and `majflt` deltas per second, including threads
  created during the interval. A minor fault can reflect a warm mapping,
  copy-on-write or first touch. It does not imply disk I/O.
* The optional evidence for individual faults comes from per-task Linux
  software perf rings. Each event includes PID, TID, CPU, monotonic time
  and minor or major classification. Default profiles omit addresses.
  No profile samples memory contents. Group by timestamp, since ring order
  follows TID. Only threads attached at the start have a ring. Watch for
  setup failures, lost or throttled samples, the default 8,192-record cap and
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
