# Separate movie submission from presentation

In the [direct playback test](DIRECT.md), a codec callback can arrive
before the requested time. Matching every callback therefore tells us
little about irregular pacing on the display.

Pass `--ez frame_samples true` with the direct launch. The player records
timestamps in memory and prints 180 rows after the stream drains. Capture
the guest log with tag and message on one line. Record the exact direct
layer name from `dumpsys SurfaceFlinger --list` on a line beginning
`LAYER=`. Capture multiple overlapping `dumpsys SurfaceFlinger --latency`
dumps for that same layer during playback. Put `SF_BEGIN` and `SF_END`
on separate lines around each dump. Sample every second, starting as
soon as the direct layer appears. Leave time for the last frames before
the Activity exits.

    python3 -B test_cinema_timeline.py
    python3 -B cinema_timeline.py "$LOG" "$TIMELINE" --csv "$PRIVATE/frames.csv"

## Read the evidence

* Input enqueue, decoded output, release and return, requested target,
  codec-reported render and callback arrival are relative to `open_ns`.
  Times ending in `_us` use integer microseconds. `play_us` precedes the
  audio play call. `sink_target_us` is the unbounded AudioTimestamp target
  used in the scheduling decision. It reads `n/a` on fallback. Audio head,
  written frames and stamp count are snapshots taken just after release.
* The join uses the layer's requested timestamp in the exact same
  microsecond bin as the release target. It checks that the matched frame
  indices rise strictly and that successive nonempty dumps overlap.
  The focused movie layer can report identical requested and ready times.
  Treat those values as a single observation. They cannot date GPU completion.
* The report separates unseen frames between the observed endpoints from
  uncovered leading and trailing frames. Missing rows can result from
  incomplete histories. Presentation intervals over 50 ms are singled out.
  With 30 fps content on this 72 Hz panel, regular intervals span two or
  three scans. Counts use the measured period of 13.9038 ms. No through-lens
  or speaker latency measurement is implied.

If the movie exits early, a trace is cut short or a target does not match,
keep the raw evidence. A failed join or incomplete callback sequence is
inconclusive. Do not fill missing rows by frame order.

With missing codec samples or several targets sharing one present
timestamp, run the same command with `--layer-only`. The log argument
is ignored in this mode. Each distinct present timestamp contributes
once to the layer cadence. Rows shared by multiple requested targets
retain their multiplicity but no target is selected. This cannot establish
which picture the panel showed.
