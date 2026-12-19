# Pace the producer and the timewarp worker

Enable `PACIFIC_GRID=1 PACIFIC_GRID_ANCHOR=1` for the private
[PACIFIC_WARP build](LENS.md). Leave the first-frame readback disabled
for timing. The default with both flags unset preserves the queue
experiment's original timer.

The nominal 72 Hz mode on this unit produced presentation timestamps
13.9038 ms apart. A nominal 13.8889 ms timer therefore drifts one full
refresh in roughly 13 seconds. This experiment uses a common monotonic
epoch and the measured period. It skips obsolete slots after a stall
and avoids rapid bursts.

The optional anchor uses one preferred Choreographer timeline at startup
on the private warp thread. The worker targets a slot 9 ms before the
predicted display phase, modulo the measured interval. It does not poll
Android every frame. The startup probe is bounded and falls back to the
unanchored clock if no usable callback arrives. Check XR_PANEL for
`aligned=1`. A fixed phase is specific to this display. There is no
feedback loop for a later refresh-rate change.

The standard 36 Hz app setting puts a scene start 700 µs after every
second warp slot. This gives 35.96 pairs/s at the measured panel rate.
Setting `PACIFIC_APP_HZ=37` keeps the warp clock but lets the app run
independently for a throughput trial. This can cause uneven repeats.
Grid timing applies only around the 72 Hz setting. It leaves the
fallback path unchanged for 60 Hz.

Test both translation units and check the same-clock arithmetic with

```sh
c++ -std=c++17 -O2 -fvisibility=hidden -DPACIFIC_GRID=1 -DPACIFIC_GRID_ANCHOR=1 \
    test-grid.cpp test-grid-peer.cpp -o "$OUT/test-grid"
"$OUT/test-grid"
```

See [QUEUE.md](QUEUE.md) for the overlapping presentation trace. Also
check the [app submission counter](scaling/README.md) and panel timestamps.
Successful warp posts do not imply that every frame reached the panel.
