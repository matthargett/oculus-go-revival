# Check one-scan warp recovery

A third queued scan can leave old poses on screen even after an isolated
SurfaceFlinger delay ends. The experimental 3.5 ms lead policy may skip a
predicted repeat when delayed frame history indicates a persistent queue.
This check follows each logged attempt through the **next** presentation.

Use the 72 Hz Pacific guest and enable these options on the Android 14
runtime build. The recovery option is off by default.

```sh
export PACIFIC_WARP=1 PACIFIC_GRID=1 PACIFIC_GRID_ANCHOR=1
export PACIFIC_APP_HZ=36 PACIFIC_GRID_LEAD_US=3500
export PACIFIC_FRAME_HISTORY=1 PACIFIC_WARP_DRAIN=1
c++ -std=c++17 -O2 test-drain.cpp -o "$OUT/test-drain"
"$OUT/test-drain"
```

The controller observes native buffer history six posts after submission.
It needs six consecutive, regularly spaced latches and presents with pose
age over three scans. Both submission and acquire must have finished
at least 1.5 ms before the previous latch. It acts only on a new,
consecutive source pair with a timely grid start, once the observed ID reaches 144.
It sleeps through the next expected repeat without holding an acquired
window image. No fence is bypassed. A further attempt needs 64 posts
and evidence of recovery below 35 ms. A late source or an unobserved
pipeline change can invalidate that prediction. Check each attempt.
The [Vulkan handoff](HANDOFF.md) is independent.

## Verify against the layer timeline

```sh
python3 -B -m unittest test_history test_recovery
python3 -B recovery.py "$run/single.log" "$run/timeline-single"
```

Use one launch with the 72 Hz grid, six-post [history](HISTORY.md) ring
and `XR_RECOVER` logging. The marker follows the history row for post
N−6 and names the source pair just posted at N. The checker requires
contiguous worker IDs and verifies that pair before comparing N and N+1.

* A recovered event has two post starts separated by roughly two scans,
  consecutive source pairs, pose age falling from over three scans into
  the range from two scans to 35 ms, and presentations one scan apart
  within 0.5 ms. The count uses native window timestamps.
* The subset prefixed `verified_` also matches two adjacent layer rows
  on both exact acquire and presentation times. A marker outside the
  layer recording can have native timing alone. Preserve the counts of
  missing and contradictory observations.
* `missing_scan` records at least 1.5 scans between these presentations.
  The interval overlaps a deferral. Other stalls can occur concurrently.
  Check the full latch trace from #179 for commits, scheduling and
  GPU timing. Use the entire layer timeline to measure overall coverage.

This check cannot establish what would have happened without the
deferral. Compare against a separate run with the same content and
recovery off. A file without markers contains no evidence of an attempt.

## Did a gap follow an attempt?

The `followup` report anchors at the exact ready and presentation times
of N, even if N+1 was unlatched. It counts the immediate layer interval
(offset 0), the following eight intervals, offsets 9 through 32 and all
other layer intervals. An anchor near the end can have partial follow-up.
The report counts those anchors under `truncated` and uses only observed
intervals. An unmatched anchor contributes no attributed intervals.
Overlapping windows are rejected. The `outside` bucket is descriptive.
Prior queue conditions select the intervention, so these are not
randomized comparison groups.

## Reject a stale recovery decision

The six-post observation can outlive the excess queue. One observed
transition had a 44.71 ms old pose at N−6. By N, another warp had
already been skipped and pose age was back to 30.76 ms. The deferral at
N coincided with a 27.84 ms gap between actual presentations.

Only after the ordinary candidate test passes, query N−2 using
[LineageOS 21's frame timestamps](https://github.com/LineageOS/android_frameworks_native/blob/lineage-21.0/libs/nativewindow/include/system/window.h#L976-L988).
The [Surface implementation](https://github.com/LineageOS/android_frameworks_native/blob/lineage-21.0/libs/gui/Surface.cpp#L300-L359)
can refresh the consumer history when latch and first refresh are pending.
Require a signalled acquire at or before submission. Latch, first refresh
and dequeue readiness must each still be pending (−2). Reject invalid
(−1), unsupported and failed queries. A late query must also veto the
deferral. Keep the existing cooldown after a veto.

Inspect `XR_DRAIN_CHECK` only on candidates. A timestamp state of 1
means available, −2 means pending, and 0 means unavailable or invalid.
A row with `allow=1` must be followed by `XR_RECOVER`. Verify the
subsequent presentation interval independently.

In a retrospective check before enabling this gate, 35 adjacent pairs
had exact layer matches across three Vulkan variants. All 33 gap-free
recoveries had N−2 ready with latch, first refresh and dequeue later
than submission. In both recoveries followed by a missing scan, all
three events had already occurred. These comparisons use the final
timestamps. They cannot establish which values a live query would have
returned.

## Replay the recent-latch check

The delayed confirmation is based on N−6. In the intervening six posts a
queued repeat may already have disappeared. If the history reports a
valid latch for N−2, `recent_latched_by_swap` says whether it occurred by
N's swap return. `recent_latch_before_swap_ms` reports that margin in ms.
An absent field leaves this check inconclusive. This replay uses later
history. It cannot show whether the timestamp was already available to
the worker or what a live query would have returned.

The checker reports vetoes separately from approvals. When a log contains
live checks, the approved pair sequence has to match all recovery markers.
Zero checks is inconclusive. Older builds did not log them and a newer
build may have had no candidates.
