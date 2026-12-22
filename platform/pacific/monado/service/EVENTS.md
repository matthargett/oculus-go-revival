# Batch Android event polls

Each xrPollEvent drains the app policy queue before it calls the
session poll. Even empty queues cost two synchronous requests. Use
`PACIFIC_EVENT_BATCH=1` with the IPC and projection experiments to
add a combined request. Rebuild and install the matching pair.

This build extends [the IPC mask](IPC.md) to 0–63. Bit 32 enables
batching after session begin. Compare 11 and 43 at nice −8, or 27
and 59 at nice −10. The fallback for unreadable mode files in this
build is 43. Verify effective flags and priorities in J, K and N.
A Q record gives PID, TID, cumulative combined session responses
consumed and the count carrying an actual event. Counters belong
to the connection.

The server only polls the session after returning an empty app event.
The client returns the prefetched result at the original session
poll site. Subsequent reads use the normal path. A valid event that
has yet to be consumed survives the next app poll, an empty result
does not. Session destruction invalidates pending responses. The
OpenXR instance serializes polling through its session mutex and
continues to handle activity lifecycle transitions in the usual
order.

Run `MONADO=/path/to/monado python3 test_events.py` with a C compiler
to exercise the patched handlers. Check focus and teardown on the
device as well as frame rate.
