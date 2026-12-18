# Time Android 14 software stereo loopback

The short submix test can finish writing before recording ends. Count
underruns while software is still supplying audio, compare two negotiated
buffer settings and verify channel identity. This shell-only diagnostic
requires the Pacific Android 14 RAM guest, software-only primary and remote
submix HALs and no `/dev/snd`. It has no microphone fallback. Raw samples
stay in process memory.

Set `JAVA_HOME` to JDK 17, `ANDROID_JAR` to the API 25 SDK jar and
`D8_JAR` to the build tools' D8 jar. Use a fresh private output directory.

```sh
bash build.sh "$OUT"
python3 -B test_verify.py
```

The build runs host tests for independent stereo markers and rejects
missing, duplicated and swapped signals. After the guest audio and
Activity services are ready, stage the two read-only outputs as
`/data/local/tmp/latency.dex` and `/data/local/tmp/apptest/run`.
Trigger one unused framework shell request. Allow 24 seconds. Check the
saved log with `python3 -B verify.py "$LOG"`. The verifier recomputes
statistics from each observation and requires a clean shell exit.

One continuous 48 kHz PCM16 stream covers two four-second windows.
The first uses the initial negotiated buffer, the second requests 960
frames. Compare actual sizes. If they match, the experiment provides two
samples of the same setting. Mode 1 indicates granted low latency. The
probe emits 32 distinct stereo markers per window, 100 ms apart, with
settling time between windows. A 24-bit sign prefix identifies each
candidate and normalized correlation checks the full 127-sample sequence.
Left and right matches must occur at exactly the same frame.

The elapsed time starts immediately before writing each marker and ends
when the application receives its first frame from REMOTE_SUBMIX. It
includes polling and scheduling in both directions. Queue depth is a
playback-head estimate. The per-window underrun counts span the first
through final marker writes. Gaps count intervals whose measured spacing
differs from 4,800 frames. Sample percentiles use nearest rank. This
diagnostic does not measure DSP timing, sound at the ear, input latency
or media lip sync. Matching all markers is a transport check. Evaluate
underruns, gaps and latency separately.

### Queue depth on Pacific

On boot 149 the 4,104-frame window had a median write-to-read time of
151.466 ms, p95 of 172.328 ms and no marker-interval underruns or gaps.
The 960-frame request reduced the median to 91.932 ms with a p95 of
92.653 ms but incurred **155 underruns and 31 discontinuities**. All
markers still arrived. The HAL negotiated mode 0 in both windows.

For follow-up tests, pass 2048 or 3072 as the single argument to the
run script. If using the fixed marker harness, substitute that constant
for 960 at the last invocation instead. Log the buffer actually granted.
