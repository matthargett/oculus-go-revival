# Verify the movie soundtrack in Android's software mixer

Cinema can drain a stereo AudioTrack even if the mixer receives silence or
the same channel twice. This diagnostic identifies the actual AAC soundtrack
during a normal launch. Run it on the isolated Pacific Android 14 RAM guest
with UID 2000, kernel 4.4.302-pacific, the software primary and remote
submix HALs and no sound devices. It uses only REMOTE_SUBMIX. It never
requests a microphone or changes permissions. Captured PCM stays in memory.

## Build and run

Build and install [Cinema](../README.md) first. Set JAVA_HOME to JDK 17,
ANDROID_JAR to the API 25 SDK jar and D8_JAR to the Android build tools'
D8 jar. Point FFMPEG at FFmpeg 7.1 if it is outside PATH. From this folder,
use a new private output directory and the exact six-second cinema.mp4
included in the APK. The builder checks its SHA-256, decodes it locally
and embeds twelve short reference patches in the DEX.

```sh
bash build.sh ../assets/cinema.mp4 "$OUT"
```

The host tests check sample alignment and attenuated stereo with dither.
They reject silence, swapped or duplicated channels and a missing patch.
They also simulate the shell launch and check the verifier against damaged
logs. No guest is needed for the build.

Stage the two files from the output directory as read-only files at
`/data/local/tmp/loop.dex` and `/data/local/tmp/apptest/run`. Wait for any
previous movie to finish. Trigger a single unused framework shell request
with about 30 seconds left in the RAM session. Keep the guest awake.

The runner resolves Cinema's MAIN/LAUNCHER activity and starts a twelve-second
48 kHz PCM16 stereo recording. One second after recording starts it launches
the resolved activity with no extras. Save the shell request log, including
its exit status. Optionally save the guest log with the PacificCinema lines
from this boot for timing.

```sh
python3 -B verify.py "$SHELL_LOG" "$GUEST_LOG"
```

## Interpret the results

Each half second supplies one 640-frame reference patch. A 32-bit sign
signature narrows the search. Both channels must match at the same captured
frame, each with normalized correlation above 0.90 and a margin of at
least 0.06 over a channel swap. A successful match establishes the sampled
stereo content. Inspect the reported spacing changes and Cinema's separate
underrun count. Short glitches between patches can escape the sample check.

If all twelve offsets agree, the optional timing check measures receipt
of each patch's first sample relative to nominal playback at 48 kHz. It
subtracts the reference sample time from AudioRecord's read completion.
The first decoded video buffer and first video release bracket the call
to AudioTrack.play. Cinema's rounded ready_ms further bounds its earliest
possible start. Both processes use the monotonic clock. The report shows
nearest-rank p50 and p95 ranges across twelve observations.

This includes mixer startup, buffering, scheduling and read granularity.
The submix route can change the negotiated playback mode and buffer.
Compare it separately from the primary output. Physical audio, speaker
latency, and optical lip sync require independent measurements.
