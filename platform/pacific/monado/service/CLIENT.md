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
