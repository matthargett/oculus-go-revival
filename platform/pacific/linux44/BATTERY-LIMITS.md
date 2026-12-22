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
