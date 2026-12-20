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

## Did an earlier buffer hold up the next one?

    python3 -B -m unittest test_history test_backlog
    python3 -B backlog.py "$PRIVATE" > queue.csv
    python3 -B backlog.py --detail "$PRIVATE" > intervals.csv

A positive ready fence for the next shown frame at or before the previous
shown frame's latch is direct evidence of ready work in the queue. Divide
by valid_previous. A missing prior latch contributes to neither count.
The layer can intentionally pace a ready frame. This observation alone
cannot identify the reason it waited.

For gaps only, estimate the first missed opportunity one scan after the
preceding presentation, minus the run's median latch-to-present time.
Compare with the earliest known acquire fence of all intervening posts
including the next shown frame. Allow a 1 ms margin on either side.
An early gap has at least one already-ready buffer. A late gap has
only late buffers and every acquire fence is known. Unclassified gaps
are inside the margin or lack evidence. A real latch can move within
a scan. Treat the split as a sensitivity check.

A long gap may cost more than one refresh slot. The estimate of old held
ticks assumes the previous frame stayed visible on empty slots and adds
one measured period per tick to the age of that frame. Use the observed
presentations for the measured age distribution. Skip the entire run on
a missing worker ID, failed history query or contradictory presentation.
