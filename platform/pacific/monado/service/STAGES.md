# Attribute late Pacific timewarps

A late acquire fence can reflect a slow compositor thread before
`vkQueueSubmit`, a wait inside that call, a queue backlog or a slow GPU.
A skipped frame can also be the successor of a late frame. Separate those
cases before changing a deadline or a rendering budget.

## Reproduce in the 72 Hz RAM guest

Add `PACIFIC_STAGES=1` to the [service build](build.sh). This includes
[deadline instrumentation](DEADLINE.md). Keep the same deadline switch,
clock policy, scene, sampling and thermal limits in each run. Use one
mode and one Monado surface per log. Save the PacificM log and adjacent
SurfaceFlinger latency snapshots with the layer header used by
[audit.py](audit.py). For an optional policy-frequency breakdown,
include `power/cpu_frequency` in the guest's boot pulse trace, use the
monotonic trace clock and pull the file after the scored window closes.
Check for lost records and trace truncation before interpreting clocks.

```sh
python3 -B stages.py LOG TIMELINE --pulse PULSE > stages.json
python3 -B -m unittest test_stages test_deadline test_timing test_audit
cc -std=c11 -Wall -Wextra -Werror test_stages.c -o /tmp/test_stages
/tmp/test_stages
```

The default interval is the DirectAHB window, or the whole log when
that marker is absent. Supply `--start-ns` and `--end-ns` for another
monotonic interval. Omit `--pulse` if the guest does not capture CPU
events. Durations in ms give p05, median, p95 and maximum in that order.

## Trace contents

Each successful, active warp emits a companion after GPU retirement.

```
Z system pose_ns first_cpu last_cpu voluntary involuntary minor major [wall_ns thread_cpu_ns] x 11
```

The endpoint CPUs, context switches and page faults bracket pose
lookup through return from the host queue submission. The 11 segments
in order are

1. Device pose lookup and preparation of eye data
2. Compositor frame views and target
3. Begin command buffer
4. Encode draw or compute commands
5. End command buffer
6. Advance the fence and prepare to submit
7. Populate submit structures
8. Check and send the deadline hint
9. Enter the queue lock
10. Host `vkQueueSubmit` including unlock
11. Queue the present, including the end counter sample

The first eight wall times must add to the PacificM W pose-to-submit
interval. The final three must add to its submit-to-queued interval.
Thread time uses `CLOCK_THREAD_CPUTIME_ID`. Small wall-minus-CPU values
can be negative since the clocks are sampled separately. Neither clock
measures GPU execution. Use [deadline.py](deadline.py) for device
timestamps and acquire residuals. Clock reads and logging have cost.
Keep this trace off by default and compare like-for-like captures.

Only adjacent display fences observed in one SF poll count. The
`covered` total includes displayed and skipped system IDs bracketed
by those observations. Gaps in the log never become drops. Each
`first_delayed` record is the first warp after the last display before
a long interval. It can itself be displayed late. A dropped successor
is a separate event. Avoid adding those two groups.

The optional frequency join uses the most recent transition from
either core of each shared pair. It reports separately any change
between pose and queue return and any endpoint crossing clusters.
The trace shows policy requests. Endpoint samples cannot exclude a
brief intervening migration. A stable policy bin alone does not prove
the actual clock throughout execution.

## Recheck the original 40 misses

Run `python3 -B missed.py LOG TIMELINE` on either a historical deadline
run without Z records or an instrumented one. Tests are in
`python3 -B -m unittest test_missed`. Both analyzers operate on logged
clocks, native-window frame numbers and SF poll rows only.

For each long display interval take the first warp after the last
display. Count it as ready if acquisition met the predicted edge.
Otherwise compare four intervals with the corresponding medians among
displayed warps outside this first-delayed set. Report the largest
excess. This isolates an observable delay without assuming the four
medians add to an exact deadline. Missing phase or timing stays
unknown. The GPU duration is the compositor's timestamp pair. The
residual includes host work, queueing, preemption and fence signaling.

The 120 s arm64 DirectAHB trials used the 72 Hz Go RAM guest, 2560×1440
Vulkan producer, mode 6 and GPU deadline hints. Run 280 used the original
binary. Run 284 added Z rows and CPU frequency tracing. Instrumentation
and run-to-run variation can change misses. Do not transfer the measured
CPU identities from 284 to individual events in 280.

| Largest excess or early completion | 280 intervals | 284 intervals |
|---|---:|---:|
| Scheduled wake to pose | 2 | 2 |
| Pose to submit marker | 24 | 35 |
| Submit to acquire less GPU duration | 7 | 10 |
| GPU duration | 0 | 0 |
| Ready at the predicted edge | 7 | 11 |
| Total long intervals | 40 | 58 |

Run 280 missed 40 scans. In 33 intervals the first delayed warp was
dropped. Seven late displays each displaced a successor. In the 24
pose cases median pose to submit took 4.830 ms versus 1.052 normally.
The seven submission residuals had a 3.523 ms median versus 0.399 ms.
The two wake delays were 2.762 and 6.316 ms.

Run 284 missed 59 scans, including one double gap. There were 57 skipped
warps, 42 at the start of a long interval. The CPU trace covered the
window. Of 8,624 covered warps, 83 had endpoint CPUs 2–3 at a stable
307.2 MHz policy. These accounted for 31 first delays and 30 drops.
Median pose to submit was 3.907 ms wall and 3.304 ms thread time.
At 1,593.6 MHz on CPUs 0–1 there were 14 first delays in 6,688 warps,
with medians of 1.072 and 0.999 ms. In all 58 first delays combined,
command pool reset, command begin and timestamp setup took 1.741 ms
median versus 0.599 ms for displayed frames. Four minor faults per
first delay on average matched the displayed population. No major
faults were observed during the measured CPU bracket.

Of 284's ten large submission residuals, two spent 3.126 and 3.452 ms
more wall time than CPU in the host submission bracket. Eight still had
1.508–4.221 ms outstanding after subtracting host submission and the
entire GPU duration. This is a lower bound because host and GPU work
can overlap. In seven of these eight, the DirectAHB producer was between
image wait return and release entry when Monado submitted. Client call
overlap is evidence to examine KGSL context retirement. It does not
establish which context occupied the GPU.

### Where the seven ready frames went

Use the preceding actual present fence as an independent phase check.
For these seven it differed from the estimate by at most 44 µs. The
window had already returned from present by 4.667–5.849 ms, the acquire
fence had signaled by 0.639–2.313 ms, and the compositor's queue wait
had completed by at least 0.480 ms before that preceding display.
Moving the GPU finish target earlier would miss this part of the path.

| 280 system ID | Acquire lead over preceding display, ms | Latch after estimated edge, ms | Next displayed ID |
|---:|---:|---:|---:|
| 468 | 1.562 | 13.25 | 468 |
| 669 | 0.639 | unavailable | 670 |
| 2487 | 1.789 | unavailable | 2488 |
| 4176 | 1.730 | 19.22 | 4176 |
| 5149 | 1.681 | unavailable | 5150 |
| 5593 | 0.709 | 12.86 | 5593 |
| 7101 | 2.313 | unavailable | 7102 |

The three known latches came later than every one of 8,551 ordinary
samples (median 1.783 ms, maximum 12.390 ms). Latch to first refresh
then took 0.63–0.71 ms, within the normal range. The earliest visible
delay is before or at SF latch. The other four had no recorded latch
and were superseded. These timestamps alone cannot identify whether SF
was runnable, blocked or declining an ineligible transaction.

In 284 all eleven early acquisitions also beat the preceding display.
Two were skipped. Five of nine late displays latched 10.92–13.84 ms
after the edge (ordinary median 1.785 ms). Three more spent
10.93–15.74 ms between latch and first refresh, above the ordinary
maximum of 8.568 ms. The remaining frame latched at 5.35 ms and took
4.81 ms until first refresh. A follow-up should trace SF scheduling,
transaction eligibility and the composition handoff separately.
