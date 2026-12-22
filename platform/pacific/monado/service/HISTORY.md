# Reconcile native and SurfaceFlinger display histories

Sampling SurfaceFlinger stops while the last few frames still have
outstanding presentation timestamps. Missing polls can undercount
misses. A separate problem is a reported ready time before submission.
Keep the ordinary strict audit. Compare two independent measurements.

```sh
python3 -B native_check.py LOG --window 1 --seconds 60 --surface TIMELINE
python3 -B -m unittest test_native_check test_ready_check test_audit test_missed
```

Use one window and either a duration ending at the first use of the
last source or explicit monotonic cutoffs. Require consecutive active
warps, ordered native timestamps, valid acquire fences, and agreement
with all available WSI timestamps. Missing WSI feedback is reported.
Only three explicit invalid presentation timestamps together, with no
corresponding WSI presentation, mark an unpresented warp. A pending
timestamp, a missing warp or a conflicting presentation prevents a
native result. The optional SurfaceFlinger check accounts for intervals
outside the history polls separately.

## One impossible ready time

In guest 294, frame 4494 has an SF ready timestamp equal to the desired
time 1.571 ms before submission. Its native acquire followed submission
by 3.616 ms. The native and SF presentation timestamp agrees exactly,
as do the acquire and present observations of both adjacent frames.
This resembles the [earlier timing anomaly](../../../../docs/pacific-response.md).
The logs cannot establish which code populated the field.

```sh
python3 -B ready_check.py LOG TIMELINE --window 1 --system 4494 \
    --start-ns 174582861211 --end-ns 234582861211
python3 -B native_check.py LOG --window 1 --seconds 60 --surface TIMELINE --exclude-system 4494
python3 -B native_check.py LOG --window 2 --seconds 10 --surface TIMELINE
```

The exclusion requires one occurrence of the impossible timestamp,
an exact presentation match and two fully matched consecutive
neighbors in the same poll. It removes both incident intervals from
the SF comparison. It never bridges the gap or replaces a raw fence.
The native measurement always retains the frame. The two real periods
were 13.942 and 13.861 ms, so this exclusion loses no miss.

| Guest and window | SF intervals | SF misses | Native intervals | Native misses | Native fresh/s | Native displayed/s |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| 293 first | 4,278 | 37 | 4,278 | 37 | 42.80 | 71.31 |
| 294 first | 4,174 | 76 | 4,237 | 78 | 40.52 | 70.62 |
| 294 second | 614 | 9 | 709 | 10 | 43.21 | 70.92 |

The two extra misses in the first 294 session are intervals 4903–4904
and 4926–4927, both after the last matched SF pair. Neither is related
to frame 4494. For multi-session browser logs, select one group with
`missed.py --window` and pass matching start and end times. For the
disputed session, call `ready_check.exclude_one` first, retain its
evidence, and pass its in-memory view to `missed.report`. The strict
single-session behavior stays unchanged.
