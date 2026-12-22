# Android 14 Monado presentation probe

Build the existing service with `PACIFIC_TIMING=1` and stage the matching pair.
Run the installation script before starting the client. The stripped guest
lacks setprop. Use the default or select `debug.pacific.monado` on a build
that provides the property service. Value 1 (default in this build) records
the existing path. Value 2 also waits for the previous per-client GPU worker
to advance the frame to the scheduled slot before predicting another frame.
The system thread remains independent. Value 0 disables the probe and gate.
Keep the same property throughout a session.

Capture the PacificM logcat tag from service startup to teardown and run
`python3 -B timing.py LOG [--sf LATENCY_LOG] [--trim-ms 2000]`.
Use one foreground client per trace. Log at sufficient bandwidth to avoid
ring buffer loss. Cadence uses adjacent renderer IDs only. Unobserved intervals are excluded
from both numerator and denominator, so report paired coverage as well. System ID gaps can
also be caused by lost log lines. Restrict to a benchmark using monotonic
`--start-ns` and `--end-ns` bounds. Run `python3 -B test_timing.py` locally.

* W records the system frame ID and native producer number. Query the exact
  number eight presents later. Exclude missing history, pending and invalid
  presents. Expect an unreported tail. The private Surface query requires the
  64-bit API 34 guest, header size 192 and native window magic. A rejected
  probe cannot report display cadence. The optional latency log uses blocks
  headed by `SURFACE UPTIME SurfaceView[Monado](BLAST)#NUMBER` followed by
  SurfaceFlinger --latency output. Match exact acquire timestamps or the guest’s VK_GOOGLE_display_timing
  desired timestamp (deadline minus 500,000 ns). Discard
  ambiguous matches and fail on conflicting present histories.
* Source rate counts changes to the first layer's submitted display time.
  It cannot establish that the pixels changed. A tracked rewarp means a reused
  source, timewarp enabled and tracked scan-start orientation. Present fences
  do not measure panel photons. The pose mark precedes the compositor's
  view lookup, so it excludes sensor acquisition and fusion.
* A brackets the optional gate at predict-frame entry. F measures the wait
  thread's synchronization and subsequent scheduling interval. This does
  not include GPU work before the waiter ran. Inspect Monado logs separately
  for fence errors. A path with no asynchronous fence produces no F events.
* Warp GPU duration uses Monado's existing top and bottom device timestamps
  when available after queue idle. Host-side submission to idle includes other
  queue work and scheduling. All timing triples are median, p95 and maximum
  in milliseconds. Missed periods use the measured 13.9038 ms scan interval.

## Experimental pacing

`PACIFIC_PACING=1` includes the probe, reads native history four presents
back to avoid expiration on the Go, and defaults to mode 3. Leave the property
unset when building this variant on the stripped guest. This is a measured
experiment for the RAM image. Production builds remain unchanged.

When the estimated work exceeds a refresh period, select the first display
slot after the work budget and remove at most one period of extra sleep.
Keep asynchronous fence ownership and the compositor's existing scheduled
frame eligibility test. The application can still request poses beyond the
four-period horizon. Such requests retain their real tracking status.

Monado's fallback timing predicts the render slot. To estimate the later
panel presentation, add a quarter-weight moving average of the observed
difference between presentation and target to compositor view lookups only.
The correction uses a verified native frame history number with positive
display timestamp, <=40 ms after pose and 0–32 ms after the render target.
It starts at zero on a new window. No position tracking is introduced.

P reports the app prediction mark, planned wakeup, observed wakeup, begin,
layer delivery, GPU completion observation and requested display time. Each
T gives the pose mark and applied correction. The corrected error is present
minus target minus correction. With `--sf-only`, require an exact SF match
for every presented frame. Use this for comparisons with the initial probe
when the eight-frame lookup had expired. Compare identical workload windows.

## Display phase experiment

The nominal 13,888,889 ns render clock drifts by a scan about every
13 seconds against the measured 13,903,800 ns panel. In two matched
Android 14 Chromium benchmark traces, 21/71 and 18/70 warps submitted
with their pose lookup 3–4 ms before a panel edge were absent from
the display history. At 7–8 ms that fell to 2/72 and 0/72.

Set `PACIFIC_PHASE=1` at build time to include the probe and experimental
app pacing. Mode 4 is the default in this build. Normal builds do not
change. The compositor uses already available presentation timestamps
from the native window or VK_GOOGLE_display_timing. It keeps mode 3
scheduling if feedback is stale or unavailable. It never waits for an
estimate. The clock accepts a period near 72 Hz, handles missed scans,
targets a wakeup 7.75 ms ahead of the next panel edge, and adjusts by
at most 100 µs per scan. The window generally presents on a later edge.
This changes neither the client synchronization contract nor the sensor
prediction guard.

Use `python3 -B audit.py LOG LATENCY_LOG --phase-bins` to check the
result. Capture the exact Monado BLAST layer every 1.2 seconds with the
format described above. The default trim is three seconds from the first
projection. Select a different trim with `--trim-ms`.

* The audit includes pairs of consecutive display records in a single
  poll, including those with intermediate submissions. Deduplicate
  overlapping polls. Reject incomplete renderer logs between endpoints.
  The timing.py cadence has a narrower requirement for consecutive
  renderer IDs and can omit missed presentations.
* Missing scans use the elapsed time between actual display fences.
  Unpresented warps are successful submissions absent between adjacent
  display records. Skipped render slots are gaps in the predicted
  compositor schedule. These quantities can overlap and should never
  be added. Each phase bin gives [submissions, unpresented warps].
* C logs the render deadline, wake, anchor, period, adjustment and
  clock source. Source 0 is fallback, 1 is native history and 2 is WSI.
  G gives WSI desired and actual time. Inspect the exact and conflicting
  timestamp counts. Error is presentation minus the requested pose time.

Run `python3 -B -m unittest test_timing test_audit` and
`cc -std=c11 -Wall -Wextra -Werror test_phase.c -o /tmp/check-phase && /tmp/check-phase`
from this directory to exercise the parsers and the scheduler.

## Bound prediction after an upload stall

A 5,228.649 ms Sponza draw drove the next app prediction 1,084.012 ms
into the future. The wait worker then spent up to 817.649 ms trying to
advance to the next scheduled frame. The GPU fence itself took at most
85.12 ms. An earlier 880.8 ms draw showed the same effect.

Build with `PACIFIC_BOUNDED=1` for the phase trial plus mode 5. Limit a
single upward sample in each predictor to its previous estimate plus two
scan intervals, before Monado's 0.2 filter. The raw P marks remain intact.
Limit requested work lookahead to 2.5 periods to reserve one period for
slot rounding and half a period for transport and sensor age. Allow the
next prediction at each hardware interval. For persistently slow apps,
an image can complete later than its requested display time. The worker
still waits for the actual fence and scheduled slot. Sensor freshness and
the four-period motion extrapolation guard are unchanged.

Run `cc -std=c11 -Wall -Wextra -Werror test_budget.c -o /tmp/check-budget && /tmp/check-budget`
from this directory. Compare prediction lead, planned sleep, app fence
wait and time to advance after that wait under the same workload.

## Hold a completed pair for pickup

In the 256 benchmark, 34 of 186 completed submissions in the last
ten seconds never appeared in a warp. Every one was followed by
another completed submission within one scan. The client waiter
could replace a completed pair once its requested display time
passed, even if the compositor had yet to pick it up.

Build with `PACIFIC_HANDOFF=1 PACIFIC_VK_CUBE=1` for mode 6. Keep
mode 5 prediction, fence waiting and the existing lock order. Only
when an overdue scheduled pair competes with a strictly newer
completed pair, allow up to 13.9038 ms for pickup. The worker
releases the slot mutex while sleeping. It stops waiting as soon
as it observes pickup. On expiry, the usual replacement policy
applies. Scheduler wakeup delay can exceed the requested sleep.

Each H row gives the two display timestamps, wait start and end
in monotonic nanoseconds and whether the old slot cleared. Compare
the older timestamp to the W source and actual display fences.
A cleared slot alone does not prove presentation. Monitor the
additional wait and fresh source rate together.

Run `cc -std=c11 -Wall -Wextra -Werror test_handoff.c -o /tmp/check-handoff && /tmp/check-handoff`
from this directory for the hold and timeout cases.

Run `python3 -B pickup.py LOG` for a single projection client.
The ten seconds up to the first use of the final source approximate
the browser's score window when the page exits at the first load.
They are independent of the exact callback clock. Pass the reported
start and end to `audit.py` with `--trim-ms 0`. Count fence waits
contained entirely inside the interval. Check scheduled timestamps
against all successful warps in that session. A timestamp missing
despite a newer source being used is absent from warps. A missing
tail that may be pending is unresolved. A hold's cleared flag alone
proves neither pickup nor scanout. Use a single-client log
with monotonic source timestamps. A warp record gap is reported and
allowed only when every observed scheduled source has positive evidence
of pickup. A gap and any unobserved source fail the analysis. Run
`python3 -B -m unittest test_pickup` to exercise gap and boundary handling.
