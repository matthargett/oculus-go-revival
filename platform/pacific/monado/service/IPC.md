# Reduce synchronous calls on the Android Chrome frame path

Build both halves with `PACIFIC_IPC=1` and the same flags used for the
control. This adds two IPC commands. Install the matching client and
service together. Keep `PACIFIC_CLIENT_TIMING=1` on both sides of an
instrumented comparison.

The guest lacks setprop. Write a decimal value from 0 to 31 to the temporary mode file
before starting each new session, for example
`echo 3 > /data/local/tmp/apptest/ipc-mode`, then
`chmod 644 /data/local/tmp/apptest/ipc-mode`. The client and service
read once at session begin. Both default to 11 for missing, invalid or
inaccessible files. Verify both masks in J and K. Combine bits by
addition. Mode 0 uses the control paths.

| Value | Change |
| --- | --- |
| 1 | Return image readiness with acquire when the server completed a zero-timeout wait. |
| 2 | If wake time has already arrived at prediction, mark the frame available before returning the reply. |
| 4 | Ask for nice −4 on the service IPC worker at first prediction. |
| 8 | Ask for nice −8 on Chrome’s OpenXR frame thread only. |
| 16 | With bit 8, try −10 instead of −8 for the same thread. |

Mode 3 measures batching. Mode 8 isolates Chrome scheduling. Mode 11
does both. Mode 27 tests −10 instead. The Chromium experiment only changes the calling thread
when its Linux thread name is `OpenXrRenderLoo` and its initial nice
is above the requested value. It requests the original priority on same-thread session
end or destruction if nice still matches the request. This assumes Chrome tears
down on that thread. Verify both N records. A different teardown
thread cannot restore it. The request makes no realtime, affinity
or clock changes.

A positive time to
wake still sends the client through its normal timed wait and wake IPC.
In the immediate case the server's P.woke timestamp records server
availability. Use the client W call to measure return to the application.
Only a successful zero-timeout image wait can replace a round trip.
The result is consumed once for the exact acquired image. A busy image
still takes the ordinary wait path with the caller's original timeout.
The client's OpenXR call order checks, graphics API synchronization,
server fence wait and compositor queue remain in place.

`PacificM N` lists client PID, TID, start flag, previous nice, effective
nice and errno at boost and restore. `PacificM J` lists service PID, TID, mask, initial nice, effective nice
and errno. The worker keeps its existing policy and CPU affinity.
Its original priority is retained if already higher. If the OS denies
the change, count the run as unboosted. `PacificM K` lists client PID,
TID, mask and cumulative counts on that thread for predictions,
consumed ready images and batched wakes. Counters are sampled starting
at prediction 1 and every 64 predictions thereafter. A separate
swapchain thread will not be included in the wait thread's counters.

From this directory run `python3 test_ipc.py` with a host C compiler.
It compiles the actual two new server handlers from the patch against
stubs and checks busy, failed, ready, immediate and future cases.
The priority tests cover same-thread restoration, a different thread,
already-higher priority and permission failure. This
does not test socket delivery or Android scheduler permissions.
