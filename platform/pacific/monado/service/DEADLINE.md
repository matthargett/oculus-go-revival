# Optional timewarp deadlines for Pacific

A utilization sample arrives after work has retired. A low sample can hide
a short, urgent timewarp dispatch. The system compositor already knows
which scan it wants and how long its last GPU submission took. It can pass
those numbers to the guest governor without setting a GPU clock.

## Android 14 RAM lab

Build the [service](build.sh) with `PACIFIC_DEADLINE=1` in addition to the
other flags for the trial. This includes [phase tracking](TIMING.md).
Use the same service, client and kernel for both arms. Use Monado mode 4
or higher, keep timewarp enabled and remove any fixed GPU floor. Keep
thermal policy and the power limits in force.

Only the Monado service UID needs access to
`/sys/class/kgsl/kgsl-3d0/devfreq/warp_deadline`. The shell enables the
experiment by writing exactly `1\n` to a readable regular file named
`/data/local/tmp/apptest/warp-deadline-enabled` before client launch.
Omit it for a control run and remove it at teardown. The compositor
rechecks once a second during continuous active rendering. This file
is a lab switch. A production build should keep the switch and sysfs
permissions under system policy.

For each active timewarp with a recent 72 Hz phase lock the compositor
sends a single ASCII line before queue submission.

```
<absolute_finish_ns> <previous_gpu_ns> <period_ns>\n
```

All timestamps use CLOCK_MONOTONIC. The finish target is the measured
phase edge nearest the scheduled wake plus 7.75 ms. SurfaceFlinger on
this guest usually latches shortly after that edge and presents one scan
later. The queueing target in Monado's fallback pacer is earlier. A late
submission skips its hint instead of rolling it into the next slot.
These are predicted deadlines. Only a display fence confirms a present.

The previous duration is the existing Vulkan top-to-bottom timestamp
pair. A failed present, expired sample or invalid duration supplies zero.
This adds no GPU waits. Losing active content or phase lock, closing the
renderer or disabling the switch sends `0 0 0\n` and closes the file.
The kernel must expire demand independently in case the process exits.
An absent or inaccessible attribute leaves the normal rendering path
running with a one-second retry interval.

## Verification

From this directory, run the sender test with mocked file operations,
the trace tests and the analyzer on one surface and mode per log.

```sh
cc -std=gnu11 -Wall -Wextra -Werror test_deadline.c -o /tmp/test_deadline
/tmp/test_deadline
python3 -B -m unittest test_deadline test_timing test_audit
python3 -B deadline.py LOG
```

The analyzer uses the DirectAHB window when present. Override with
`--start-ns` and `--end-ns` as needed. It pairs PacificM C and W by exact
desired timestamp, discards unavailable phase estimates and distinguishes
a late acquire from a display fence more than half a scan after the
expected present. Unobserved presents stay unknown. Positive acquire
margin is time remaining before the finish target. Durations are p05,
median, p95 and maximum in milliseconds. The submit-to-acquire residual
includes scheduling, GPU queueing and fence overhead.

PacificM Y logs the first successful hint and every 72nd thereafter.

```
Y system_id target_ns previous_gpu_ns write_ns peak_ns sent skipped errors
```

Counters are cumulative. Write time includes formatting and the sysfs call.
Peak is the maximum since the previous sample. Coverage counts accepted
writes between the first and last matched samples divided by the system
ID span. Missing W rows are reported separately. Null hints mean no
matched samples. Check the kernel counters and any `deadline open` or
`deadline write` errors before attributing a difference to the governor.

For a paired SurfaceFlinger latency capture, run
`python3 -B deadline.py LOG --sf TIMELINE`. The display section uses only
adjacent frames observed together in a single BLAST poll. A skipped ID
requires complete W records between those two presents. Overlapping polls
are deduplicated and conflicting histories fail the join. A long interval
exceeds 1.5 scans. It can span one or more dropped warps or precede a
drop. The pose-to-submit and residual counters can overlap.

For each group, `hint_bracketed` counts measured warps within uninterrupted
runs of accepted hints between adjacent Y samples. For those warps only,
`pose_submit_minus_peak_gt_2ms` subtracts the entire sampling interval's
peak successful hint-write time before testing the two-millisecond
threshold. This conservative lower bound still includes other work and
preemption. It cannot identify the blocking call.
