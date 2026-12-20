# Align the first direct movie frame to audio

The first video output already exists when audio starts. On the Pacific
software primary, the playback head can advance before the output clock
has a useful timestamp. Scheduling frame zero immediately from the head
then switching to the audio presentation clock introduces an extra wait
between the first two frames.

Direct playback now waits for a fresh positive audio frame position before
scheduling the first picture. If there is no usable timestamp within 160 ms
of the play call, the original playback-head fallback remains available.
The video loop checks cancellation and audio failure during the wait. This
change leaves the streaming buffer size, audio writer and texture path
alone.

The default decoder release lead stays at 15 ms.
Increasing the lead gives SurfaceFlinger more time to acquire the frame.
Playback still follows the audio clock. Compare both paths on one build
using the [movie timing probe](TIMELINE.md). Add the flags below to the
direct launch, preserving the same clip and buffer size.

| Trial | Flags |
| --- | --- |
| Playback head fallback, original lead | `--ez wait_sink false --ei lead_ms 15` |
| Wait for the sink with original lead | `--ez wait_sink true --ei lead_ms 15` |
| Wait for the sink with earlier release | `--ez wait_sink true --ei lead_ms 34` |

The lead accepts 5 through 50 ms. The 15 ms comparison retains the old
poll interval. Other leads shorten the final sleep near the deadline.
Report the first requested and displayed intervals, steady gaps and
audio underruns separately. A startup improvement alone cannot establish
smooth sustained output.

The raw layer history showed 4 long intervals for the original
scheduling. Only 2 survived the [release and adjacency checks](INTERVALS.md).
The corresponding gated counts were 5 at 15 ms and 10 and 7 at 34 ms. The sink gate eliminated the large first target jump
but a longer lead did not improve steady presentation. Keep the old lead
as the control and measure the layer before changing it.
