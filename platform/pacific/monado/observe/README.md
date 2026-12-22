# Combine non-thermal observers for Pacific timing runs

Parallel guest shells spawning sleep and grep can compete with display
work. In the two-minute deadline run 280 all seven ready-frame gaps
intersected the possible timestamp range of a telemetry poll. The
corresponding fraction for ordinary display intervals was 1,573 / 8,510.
In the instrumented follow-up 284, the counts were 5 / 11 and 1,639 /
8,493. These are overlapping 10 ms uptime bins. They establish neither
exact simultaneity nor causation.

Keep the temperature monitor, independent thermal abort, CPU state
checks, charging gates and hardware limits active. Replace only the
parallel BCL, IRQ, KGSL clock and warp-hint readers in the temporary
guest. Compare fixed workloads and collect matching display histories
with the same cadence on both arms.

## Sampling

Build with `bash build.sh /path/to/private/reader` and the Android NDK.
The arm64 PIE requires the guest bionic linker at `/system/bin/linker64`,
the 4.4.302-pacific RAM kernel and shell UID 2000. It refuses the normal
device boot path. NDK 30's static bionic aborted at startup on this
kernel with `MADV_WIPEONFORK failed`. The dynamically linked build
recorded five test samples on 289 before the scored interval. The
scored run used the original four observers throughout.

Use only a private
temporary directory on the guest's tmpfs and verify its digest after
staging. Run it once on the RAM guest shell, stream stdout through
`J=clock-directory G=hints-directory python3 -B split.py RUN` on the
host and leave stderr separate. Choose an unused run identifier and
existing private directories. The output paths must not already exist.

The sampler sleeps 445 ms between reads and runs for at most 380 s
on a healthy guest. It opens the sensor files once and samples all
four streams together, writing no sysfs values. A hotplug condition
includes the existing tail of relevant pulse diagnostics. A missing
channel fails sampling. Do not score runs with an incomplete stream.

| Output suffix RUN | Contents |
|---|---|
| J/bcl | BCL setup, online mask and status |
| J/irq | Matching status plus battery interrupts |
| J/clock | GPU clock and power limits |
| G/tele | Minimum power level and deadline counters |
| J/probe | Uptime and monotonic start and end of each read batch in ns |

The probe duration excludes the final output flush and downstream USB
work. Do not equate it to total diagnostic overhead.

## Verify

Run `python3 -B -m unittest test_reader` here and
`python3 -B -m unittest test_overlap` in the service directory.
The sampler test uses a synthetic sysfs tree in a temporary directory.
For older runs, pass all independently timestamped streams to
[overlap.py](../service/overlap.py). For the combined trial use
`--precise PROBE` instead of the four polls. Include the same independent
thermal and memory samples. The SurfaceFlinger snapshot times are
extracted automatically. One observer hit is sufficient to count a
window, even when several observers overlap it.

```sh
python3 -B ../service/overlap.py LOG TIMELINE --poll HEAT --poll PRESSURE \
    --poll BCL --poll IRQ --poll CLOCK --poll TELE
python3 -B ../service/overlap.py LOG TIMELINE --poll HEAT --poll PRESSURE \
    --precise PROBE
```
