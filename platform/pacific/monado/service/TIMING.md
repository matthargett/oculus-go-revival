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
