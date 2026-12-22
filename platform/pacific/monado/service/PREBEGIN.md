# Prepare the command buffer between timewarps

Resetting and beginning the compositor command buffer, resetting the
timestamp queries and writing the first timestamp took 0.599 ms
median on displayed frames in [the instrumented trial](STAGES.md).
None of these steps depends on an eye image or pose.

Build the [RAM service](build.sh) with `PACIFIC_PREBEGIN=1`. This
enables `PACIFIC_STAGES` and leaves CPU placement as a separate choice.
The option applies only to the pinned one-buffer renderer. The early
prefix is valid only after its existing queue wait succeeded and the
old timestamps were collected. It requires active phase-locked timewarp
with at least 2 ms left before the next estimated wake. GPU timestamp
commands execute on the next submission, regardless of record time.

Only the immediately following frame can use the recording. The command
pool, command buffer, query pool and rendering path must match. A miss
or failure goes through the original reset path. Every frame still
reads poses, encodes its own stereo data, submits and retires as before.
This moves host work to an earlier interval. Account for time there as
well as on the critical path, including any increase in the next wake
delay.

```
B system start_ns elapsed_ns cpu_ns minor major success consumed
```

A zero start denotes no attempt. `consumed` refers to the previous
frame's recording. Run in this directory.

```sh
cc -std=c11 -Wall -Wextra -Werror test_prebegin.c -o /tmp/test_prebegin
/tmp/test_prebegin
python3 -B -m unittest test_prebegin
python3 -B prebegin.py LOG
python3 -B stages.py LOG TIMELINE --pulse PULSE
python3 -B missed.py LOG TIMELINE
```

The C test checks both graphics paths, resource changes, skipped frame
numbers, failure, single consumption and the remaining-time guard.
The log audit rejects early reuse and checks the measured interval
against the previous retirement and the next pose.

A missing companion normally stops the audit. Use `--allow-partial`
to list and exclude incomplete joins. Each use still requires an
observed successful start, previous retirement and next pose.
Contradictory timestamps or consumed failures always reject the audit.
Compare both `active` and `measured` counts when using this option.

## Two-minute DirectAHB result

Both trials kept CPUs 0–1 for the compositor and the existing GPU
deadline policy. Trial 289 also traced the SF leader and Adreno batches,
and the headset ran cooler. Both kept the four original telemetry
readers. One comparison cannot separate those effects.

| Measurement | 286 ordinary begin | 289 early begin |
|---|---:|---:|
| Displayed begin median / p95, ms | 0.591 / 0.834 | 0.004 / 0.005 |
| Displayed pose to submit median / p95, ms | 1.082 / 1.512 | 0.579 / 0.885 |
| First delays dominated by pose to submit | 5 | 0 |
| Covered display time, s | 119.822 | 119.461 |
| Missed scans | 40 | 42 |
| Unpresented warps / skipped slots | 34 / 6 | 39 / 3 |
| Presents / fresh sources per s | 71.59 / 69.84 | 71.57 / 69.39 |
| TSENS median / peak, °C | 61.1 / 62.4 | 57.9 / 60.8 |

Trial 289 had 8,622 active rows. Use `--allow-partial` on prebegin.py
and `--allow-missing-shown` on stages.py. Ten joins lack B, Z or the
previous record, including three ordinary displayed frames without Z.
All 42 long intervals retained a stage record. Among the 8,612 complete
joins, 8,599 used a prepared prefix and 13 fell back. All 8,599 measured
attempts succeeded. Preparation took 0.555 ms median and 0.896 ms p95.
It moved roughly two of the usual four minor faults per frame earlier.
No major faults were counted.

Of 8,595 attempts with a clock record, one exceeded the estimated
next wake. Frame 1319 spent 11.920 ms preparing, only 0.673 ms on CPU.
It finished 5.174 ms after the extrapolated wake. The next frame
targeted a slot one scan later and displayed after a double interval.
This explains one skipped slot even though the new buffer was ready
for its revised target. The critical path shrank, but the experiment
did not improve frame delivery. Leave it off by default.
