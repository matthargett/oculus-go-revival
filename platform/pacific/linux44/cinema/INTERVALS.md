# Exclude impossible Cinema intervals

Use the [timing probe](TIMELINE.md) to collect a direct-playback log
and overlapping SurfaceFlinger histories from the same launch.

    python3 -B cinema_intervals.py "$LOG" "$TIMELINE" --csv "$PRIVATE/pairs.csv"
    python3 -B -m unittest test_cinema_timeline test_cinema_intervals

The first reported present can precede the decoder's release call.
On one portrait launch its timestamp was 38.93 ms before the call.
Counting the next timestamp as a 125.13 ms hold would overstate the
evidence. A timestamp shortly before the requested target can still
be valid when submission happened earlier.

Accept a pair only when two successive distinct layer timestamps each
have a unique target matching the app log to the microsecond, their
frame indices are consecutive, and both timestamps follow the start of
the corresponding release call. Allow one microsecond for truncation by
requiring at least that much elapsed time. Shared timestamps, repeated
targets, missing samples and impossible timestamps break the sequence.
Report the excluded pair count out of the movie's 179 possible pairs.
This excludes uncertain intervals from attribution. Keep the raw layer
counts alongside the result because a dropped or unobserved frame can
also create a real pause.

For retained pairs the gap is the requested interval plus the change
in target-to-present delay. Compare decoder output spacing and release
lead to tell whether the requested schedule slipped. The delay after
the target can include SurfaceFlinger, GPU or hardware composition and
panel cadence. A layer history cannot split these stages on its own
or prove physical scanout.
