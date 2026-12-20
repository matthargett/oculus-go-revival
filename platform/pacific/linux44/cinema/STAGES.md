# Match Cinema presentation stages

Collect a [guarded movie interval trace](INTERVALS.md) and a text
kernel trace over part of the same run. The kernel trace must include
SurfaceFlinger graphics markers and display-zero `mdp_commit` events
on the app's monotonic clock. Include Adreno command batch queued and
retired events for client composition. Keep the ftrace header.

    python3 -B cinema_stages.py "$LOG" "$TIMELINE" "$TRACE" --csv "$PRIVATE/stages.csv"
    python3 -B -m unittest test_cinema_timeline test_cinema_intervals test_cinema_stages

Check that the number of decoded events matches the header and reject
overwritten buffers. Reconstruct the requested time from `presentIn`
and use the next matching layer latch. Require one target within 1 ms
and one primary display commit within 2 ms of the layer's present time.
These windows tolerate marker and logging delays on this panel. Check
both residual columns and matched counts before analyzing any timings.

Only assign a GPU interval when the request contains a single nonzero
RenderEngine submission with an exact context and timestamp match at
retirement, between latch and reported present. This interval includes
queueing. It does not isolate shader execution. A missing command can
also result from trace boundaries or multiple submissions. Confirm
hardware composition from a separate SurfaceFlinger dump.

For two adjacent matched frames, the gap equals the target interval
plus the change in target-to-latch time and the change in latch-to-present
time. A positive latch offset means the latch marker followed the requested
time. Where both GPU intervals exist, split the second change into time
until submission, queue to retirement, and retirement to present. Some
work overlaps. Keep request cadence and the number of matched pairs
alongside each comparison. A trace ending before a long interval cannot
explain that interval.
