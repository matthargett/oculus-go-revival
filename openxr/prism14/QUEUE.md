# Measure timewarp queue delays

Use the single-thread Prism clients, Android 14 and the opt-in [warp runtime](LENS.md).
The worker can now wait for a Vulkan window image before taking the producer
lock. It still serializes queue submission, presentation, eye lifetime and
the late pose with the producer. An image already acquired stays reserved
across retries. If the device offers MAILBOX, the worker uses it to replace
a queued frame. Other drivers retain FIFO. The shared EGL context requests
swap interval zero. Check XR_WSI at launch.

The default app request is 36 Hz. To test throughput headroom, set
`PACIFIC_APP_HZ=37` for the runtime build. This changes the OpenXR display
period supplied to Prism. It can also introduce uneven repeats. The warp
worker continues to target the panel rate. XR_COST reports maxima per
logging period. Dequeue includes the reusable frame fence and Vulkan
window acquisition. Submit includes lock acquisition, draw and present.
The values are wall times and can include scheduling delays.

## Collect one active window per file

With UID 2000 in the RAM guest, set `layer` to the exact focused
PrismSurface name in `dumpsys SurfaceFlinger --list`. After warmup, run
the following in one guest shell. Keep captures and launch transitions
outside these intervals.

```sh
echo "$layer"
n=0
while [ "$n" -lt 19 ]; do
    toybox sleep 1.32
    echo SF_BEGIN
    dumpsys SurfaceFlinger --latency "$layer"
    echo SF_END
    n=$((n+1))
done
```

Run `python3 -B test_timeline.py` and `python3 -B timeline.py TRACE ...`
on the host. Adjacent dumps must overlap. The report collapses repeated
rows by desired timestamp, discards incomplete fences, rejects conflicts
and counts missed 72 Hz intervals by rounding each gap in units of the
nominal period. Triplets in the report give median, p95 and maximum.

The first SurfaceFlinger timestamp is desired presentation. The other two
are actual presentation and frame ready. Ready can precede desired. The
difference between desired and actual is useful for comparing queuing
on the same stack. It excludes much of the render path and cannot establish
motion-to-photon latency. Count successful app submissions, warp posts and
actual presentations separately. An asynchronous queue may discard posts.
