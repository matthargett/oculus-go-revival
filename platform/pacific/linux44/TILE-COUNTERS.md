# Measure tile traffic in the Go RAM guest

A5xx has GMEM transfers, cache counters and visibility stream counters.
They answer different questions. A memory write may be the required
final store of a correctly binned tile. The counter set cannot by itself
identify an overflow, an attachment spill or the affected render pass.

Use the [held slot audit](GPU-SLOTS.md), its optional software epoch log
and the app fault-site build, preserving all original isolation and
return checks. Keep the traces on the private host. The two helpers
differ only in slot acquisition order.

```sh
export PACIFIC_KEEP=1 PACIFIC_LM=1 PACIFIC_FAULT_SITES=1 PACIFIC_TILE=1
PACIFIC_GPU_AUDIT=1 ./build-pacific-counters.sh "$PRIVATE/forward"
PACIFIC_GPU_AUDIT=reverse ./build-pacific-counters.sh "$PRIVATE/reverse"
python3 -B -m unittest test_gpu_slots test_tile_rates
python3 -B tile_rates.py --json "$PRIVATE/run" > "$PRIVATE/run/tile.json"
```

If requests are over 50 seconds apart, build the two helpers with
`PACIFIC_KEEP_SECONDS=120` as well. This changes only the idle timeout
on held references in the temporary watcher. Each completed sample
renews it. Keep the 24-request cap and guest safety limits in effect.
Check for `PMU lease released` **between** samples. After that line,
later GETs can acquire new slots during rendering even if all reads
within a sample have the same epoch. Discard those rates and repeat
from Home. An unexpired lease still needs the startup and alias checks.

Record the first reservations in Home. Confirm the GPU restarted while
they were held before launching the app. Use the same app, resolution,
panel timing, effects and capture order for both trials. The script
requires all 32 selectors. It excludes intervals without paired startup
epochs, intervals crossing startup and negative deltas. A dash or null
indicates no usable measurement or a lockstep candidate. Examine raw
slots and deltas before drawing conclusions.

Each `PMU tile` line reports GMEM capacity in bytes from
`KGSL_PROP_DEVICE_INFO`. All rates are device-wide events per second.
The eight extra events use the
[A5xx selectors](https://gitlab.freedesktop.org/mesa/mesa/-/blob/main/src/freedreno/registers/adreno/a5xx.xml)
and [Marlin KGSL groups](https://github.com/LineageOS/android_kernel_google_marlin/blob/81dd0ed4bd78799e5313771e7abd9f13293fcf83/include/uapi/linux/msm_kgsl.h).

| Block | Selector | Meaning |
| --- | ---: | --- |
| UCHE 8 | 17 | VSC write requests |
| UCHE 8 | 29 | GMEM read beats |
| RB 11 | 0 | Busy cycles |
| RB 11 | 1 | Stall cycles waiting on CCU |
| RB 11 | 16 | Color writes |
| RB 11 | 17 | Total pass |
| VSC 23 | 0 | Busy cycles |
| VSC 23 | 3 | EOT events |

VSC activity concerns per-bin visibility streams. Treat zero events
as an observed counter value only. Separately check whether an app
programmed hardware binning, GMEM or direct system memory and whether
the programmed attachment footprints fit the reported capacity.
Neither an A530 register footprint nor a visibility buffer's capacity
is a measurement of compiler-generated scratch loads.

## Reading long captures

`tile_rates.py` prints a lease status for each sample. Home primes the
selectors. Its rates are hidden. A later row must have a continuous
32-slot lease and the same group, slot and countable for each event
as in Home. All 32 must already be present before the app requests them,
with no new command processor assignments. A GPU startup must separate
the last Home read from the first app read. Otherwise the JSON contains
nulls for every rate. A `held` row can still contain individual nulls
when two selectors move in lockstep. CPU task counters and application
timestamps are independent of these GPU checks.
