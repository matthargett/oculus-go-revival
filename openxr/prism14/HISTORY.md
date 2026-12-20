# Where does a warp wait?

This diagnostic is for the arm64 LineageOS 21 RAM experiment. It uses
[private native window operations](https://github.com/LineageOS/android_frameworks_native/blob/lineage-21.0/libs/nativewindow/include/system/window.h)
on the window producer thread. Its SDK, size and magic checks narrow the
risk of an ABI mismatch. They cannot guarantee compatibility on another
ROM. Leave it off for distribution.

Enable PACIFIC_WARP=1 and PACIFIC_FRAME_HISTORY=1 in the runtime build.
When using PACIFIC_GRID=1 and PACIFIC_GRID_ANCHOR=1, PACIFIC_GRID_LEAD_US
chooses the wake lead in microseconds (0–13903, default 9000). Rebuild
the runtime for each trial. Time each client with the same work and
window orientation. Frame logging can itself perturb timing.

Keep the raw log with unprefixed PacificXR lines in vulkan.log, gles.log
or dawn.log. Capture dumpsys SurfaceFlinger --latency for that same
PrismSurface in timeline-vulkan, timeline-gles or timeline-dawn. Include
LAYER= followed by the complete layer name. Bracket each dump with
SF_BEGIN and SF_END. Collect overlapping windows roughly every 1.28 s.
Optional files trace1 through trace5 correspond to Home, Vulkan, GLES,
Dawn and Cinema. Check the per-CPU trace buffers for overwrites.

    python3 -B test_history.py
    python3 -B history.py "$PRIVATE" --json

Each row contains the window ID, stereo pair number, publish, loop entry,
late pose sample completion, swap return, next advisory composite deadline,
composite latency estimate, history query status and nine native timestamps.
Times are monotonic nanoseconds. The six-post delay fits the Lineage history
ring. Start and finish logging outside the focused interval to allow for
the delay. Negative fields can indicate unavailable or pending data.

Join only on exact acquire fence time. Require the same present timestamp
when available. Refuse a conflicting present, a duplicate ready timestamp,
missing coverage or multiple producers. The producer's requested time and
the layer's desired time are different fields. Each distribution reports
median, nearest-rank p95 and maximum in milliseconds. The advisory deadline
is the next one queried after swap. The rounded latch offset counts panel
periods from that reference. A blocking swap can roll the reference. It
does not establish a contractual submission deadline.

A repeated pair with a new pose is normal. Count skipped source numbers
only between the first and last shown pairs. A missing slot is a long
gap between layer presentations at the measured 13.9038 ms period.
An old pose is a separate test, more than three periods from sample to
presentation. No timestamp here measures the sensor sample age, panel
illumination or total motion-to-photon latency.
