# Android client timing

Add `PACIFIC_CLIENT_TIMING=1` to the `PACIFIC_HANDOFF=1 PACIFIC_VK_CUBE=1`
RAM guest build. This is opt-in instrumentation for Android Clang. The
service IPC format, wait conditions, queue depth and clocks stay the
same. Use `python3 client.py refocus.log` next to `timing.py`. Tests run
with `python3 -m unittest test_client`.

The client logs successful swapchain creations as `PacificM C` followed
by PID, TID, width, height, array size, face count, samples, mip count,
format, usage flags and allocated images. `PacificM R` carries PID,
TID and batched call records. Each call has its code, monotonic start
and end, then thread CPU start and end in nanoseconds. Batches flush
at xrEndFrame or when almost full. A thread exiting with a partial
batch can leave the last few calls unreported.

| Code | Call |
| --- | --- |
| P | xrPollEvent |
| W | xrWaitFrame |
| B | xrBeginFrame |
| A | xrAcquireSwapchainImage |
| I | xrWaitSwapchainImage |
| R | xrReleaseSwapchainImage |
| V | xrLocateViews |
| L | xrLocateSpace |
| S | xrSyncActions |
| E | xrEndFrame |

The default window ends at first use of each session's last source,
covering at most the preceding ten seconds. For exact scoring compare
the printed nanosecond interval to the browser trace. Each API series
counts calls starting and ending in that interval. The span and gap
series include only same-thread B-through-E batches bracketing both
server begin and delivery timestamps of one P event. Compare matched
and server counts before interpreting timings.

Outside time includes browser work, other calls, time off CPU and
instrumentation. A gap is measured from the previous API return to
the next entry. Time off CPU alone cannot distinguish a scheduler
delay from a GPU fence wait. Compare a trace and an uninstrumented
control before attributing a cost to any single subsystem.

## Locate a browser callback gap

For a single [WebGPU queue diagnostic](../../../../browser/pacific/samples/GPU-PASSES.md)
and a client timing log from the same boot, run
`python3 xr_queue.py queue.log refocus.log` and `python3 test_xr_queue.py`.
Use the observed JavaScript callback entry on the browser's monotonic
clock. The XR frame timestamp is a prediction on a different timeline.

This join assumes one stereo pair per callback, the same Android
monotonic timebase with a constant origin offset, and one thread
issuing WBAIVSLLRE in that order. Polls can occur between calls.
The last locate must return before the JS callback and the application
must create its completion promise before the browser releases the image.
Try every contiguous alignment on every observed thread. Reject missing
or ambiguous matches. Do not infer an exact origin from the best fit.
A lost complete batch cannot be detected in every trace.

The default allows 0.2 ms per JS stamp. Use `--precision-ms 0` to analyze
the recorded values without a timer error allowance. The reported ranges
bound individual means, accounting for requests delayed beyond release.
Extremes for different stages can require opposite clock offsets.
`outside_release_to_locate` bounds both ends together. These intervals
may include GPU work, off-CPU time and browser IPC. Neither endpoint
identifies a particular fence or thread stall.

On boot 288 all 295 profiled 1× callbacks aligned at wait index 227.
The next closest offset required at least 107.49 ms of combined clock
error. Across 293 intervals with observable two-slot gating the mean
request-to-callback gap was 30.711 ms. Release through end return took
3.35–3.39 ms, end to the next wait took 1.73 ms and wait through the
last locate took 4.40–4.41 ms. Both outside portions together took
20.78–21.64 ms with the default allowance. Only 7.581 ms of the longest
249.1 ms gap lay between release and the following last locate.
The profile includes GPU query and readback overhead.
