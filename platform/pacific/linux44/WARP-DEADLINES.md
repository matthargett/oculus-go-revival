# Pacific timewarp governor experiment

Use `prepare.py --warp-deadlines OCULUS DONOR TARGET` for the Linux 4.4
RAM-boot build. The default source series stays unchanged. In the guest,
keep `msm-adreno-tz` selected and leave the min and max frequencies and
thermal constraints alone. A build with this patch starts without a vote.

## Protocol

The single Adreno GPU exposes
`/sys/class/kgsl/kgsl-3d0/devfreq/warp_deadline`. Its mode is 0644.
Allow only the trusted compositor to write it. If Monado needs ownership,
set that in the temporary guest after the node appears. Never grant all
applications write access.

Immediately before a warp submission, send three decimal integers separated
by single spaces, optionally ending with a newline, in one write.

```
deadline_monotonic_ns previous_gpu_duration_ns period_ns
```

Use the next intended display deadline on CLOCK_MONOTONIC, within one
period of the write. Supply a completed GPU duration from timestamp queries
(0 if unavailable), up to 100 ms. The period must be 8 through 25 ms.
Skip stale deadlines and unlocked timing. End the stream with `0 0 0`.
Invalid writes return an error and never renew a vote.

Read the same file for counters. `hints` counts accepted submissions,
`rejected` invalid writes, `expired` observed lease expirations,
`raised` governor decisions lifted above the stock target, `kicks`
synchronous update attempts, `errors` failed updates and `clears`
explicit resets. `hz` reports the requested vote. Measure actual clocks
separately. `cycles` estimates the work, `budget_ns` the GPU allowance
and `left_ns` the remaining lease.

## Policy and limits

The first hint records the submission frequency. Each new sample
estimates work from GPU duration times the preceding submission frequency.
An exponential average gives each new observation 25% weight. This is an
estimate because the clock can change during execution. The governor reserves
1/28 of a period for queueing, floors the remaining budget at 1/4 period and
allows 250 µs jitter at the previous vote. It selects the lowest available
operating point that fits. Ordinary workload votes can demand more. Rising
requests call the standard devfreq update path before submission. Thermal
and power ceilings still apply.

The vote expires after 1.25 periods. The next evaluation then uses stock
policy. The clock need not drop immediately if the GPU is idle or its sample
bin is incomplete. The predictor forgets work after four periods without
feedback. Suspend, explicit reset or failed devfreq update clear it immediately.

Run `python3 -B test_warp_deadline.py` with a host C compiler. The fixture
compiles the patched predictor and sysfs callbacks against a simulated
clock and devfreq table. It tests malformed input, rising and falling votes,
stock demand, frequency caps, expiration, stale feedback and update errors.
Hardware validation still requires matched runs with and without timing
hints, measuring compositor deadlines, actual clocks, temperatures and
power on the same scene.
