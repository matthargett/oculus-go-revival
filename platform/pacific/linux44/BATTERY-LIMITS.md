# Distinguishing power mitigation from a temperature limit

Use the read-only monitor while a disposable Pacific RAM run is already
active. Keep the existing early return and hardware protections enabled.

```sh
adb -s PACIFICRAM shell sh -s 300 <watch-bcl.sh >power-samples.txt
```

The optional argument counts samples, about two per second. The monitor
requires the guest's shell UID and kernel version. It reads the live
controller configuration and the big-endian temperature trip cells in
the device tree. Save the output locally with the matching kernel and
start-of-run battery state. The PMIC interrupt lines are cumulative
counts per CPU. They catch transitions shorter than the polling period.
Missing counters are different from counters that stayed at zero.

On this Go the battery current limiter (BCL) reports hotplug masks of
12 (bits 2 and 3) and a maximum frequency of 1,056,000 kHz. In the
kernel source, drivers/power/supply/qcom/battery_current_limit.c uses
bcl_handle_hotplug and update_cpu_freq to make these requests together.
A low voltage state or low charge uses the SOC mask. High battery current
uses the ordinary mask. Both happen to be identical on Pacific.
Do not use the CPU mask to distinguish these three triggers.

Check the vph_state and ibat_state fields for the low (0), high (1)
and disabled (2) enum values. With the optional --profile-fences
guest, the script also prints recent mitigation trace lines when a
mask transition or unexplained CPU removal occurs. Check the raw
trace and the irq counts in the same time interval before attributing
the cause. A frequency sample at 1,056 MHz can also be an ordinary
operating point. Compare the **maximum** and the active CPUs.

## Short GPU frequency experiment

With Monado timewarping at 72 Hz, the WebGPU selection diagnostic at
960 × 1080 per eye sampled 315 MHz at every poll of its ten-second display
window. The 640 × 720 version sampled 214 MHz in 16 of 19 polls. It
rendered below 37 fps despite the lower resolution. Use the following
experiment to check the contribution of frequency scaling.

Only for the RAM-only activities guest with interactive CPU limits,
add `--kgsl-min-trial`. The default is unchanged. This build requires
a matching Pacific kernel, absent boot block device, all four cores,
a clear battery limiter mask, enabled battery limiter, readable TSENS
values below 76 °C and unconstrained KGSL maximum and thermal levels.
The worker checks the device's descending frequency table for a
nonmaximum 510 MHz entry. It never raises an existing frequency ceiling,
sets a voltage, forces the GPU awake or writes a thermal or battery limit.

At 158 s uptime the worker tries to raise the minimum operating
frequency. It polls every 500 ms. At 292 s uptime or an earlier guard
failure it requests the previous minimum and reads it back. Check the
`pacific-fw: GPU trial` lines in dmesg. Record `gpuclk`, `min_pwrlevel`,
`max_pwrlevel`, `thermal_pwrlevel` in /sys/class/kgsl/kgsl-3d0 alongside
the independent current limiter and temperature logs. Skip the result if
the level did not change. Always check restoration. This is a one-boot
diagnostic without a persistent service. A worker crash may leave a
changed minimum for the remainder of that RAM boot.

Run `python3 -B -m unittest test_kgsl_min` in this directory to check
table parsing, writes, readbacks, restoration and guard conditions
against private host fixtures. Collect comparable page scores separately
from actual display timing. Temperature and frequency samples do not
measure total board power.

## Same-boot hardware buffer comparison

A less expensive producer can leave the GPU in a lower operating point
for the shared compositor. To compare the two producers at a matched
clock, use `--direct-ahb-trial` on a temporary Monado guest with
`--activities --interactive-cpu`, a pinned Monado pair and at least
224 seconds of guest lifetime. This option is mutually exclusive with
`--kgsl-min-trial`. Both remain off by default.

The worker waits for the direct AHB test script's start marker in the
guest's temporary test directory between 125 and 166 seconds uptime.
It verifies the existing power guards and requests the 315 MHz minimum.
It polls every 250 ms, restoring the previous minimum on the final
test's stop marker, any guard failure or 223 seconds uptime, whichever
comes first. It also records the sampled frequency and readbacks.
Missing start, stale stop and absent or invalid operating points skip
the request. As with the 510 MHz trial, worker failure can leave the
minimum applied until RAM boot exit.

Use the [direct probe instructions](../../../openxr/direct-ahb/README.md).
A floor is not a fixed frequency. Accept a matched-clock comparison
only when every poll in the scored windows reports 315 MHz, ceilings
remain unchanged and the worker confirms restoration. The device can
still change frequency between samples.
