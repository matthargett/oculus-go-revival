# Go Cinema for Android 14 — bounded audio streaming

[SurfaceView comparison](DIRECT.md) covers direct decoder output
and per-frame timing on both streaming paths.

Cinema shares Prism's landscape orientation to avoid a display rotation
on every handoff. It requests a same-resolution 60 Hz mode for the
30 fps movie when available. The selector also accepts 72 Hz for 24 fps.
With only 72 Hz exposed, the 30 fps clip leaves the mode to Android.
This avoids an unsupported vote. It cannot produce an even 2:2 cadence
on that panel mode. Check the actual mode in the direct window log.

The Android launcher opens the direct SurfaceView with a 3,072-frame
buffer, low-latency AudioTrack request and adaptive growth. This size
avoided the early underruns seen at 2,048 frames after switching from
Dawn. To exercise the same intent from the guest, use

```sh
component=$(cmd package resolve-activity --brief --user 0 \
  -a android.intent.action.MAIN -c android.intent.category.LAUNCHER \
  -p org.gorevival.cinema14 | toybox tail -1)
case "$component" in org.gorevival.cinema14/*) ;; *) exit 1 ;; esac
cmd activity start -W --user 0 -a android.intent.action.MAIN \
  -c android.intent.category.LAUNCHER -n "$component"
```

Resolve the launcher component first. A package-only start returned
an unresolvable intent because the launcher filter lacks CATEGORY_DEFAULT.
The screen also timed out during installation in one trial. If the guest
is asleep, wake it with `cmd input keyevent 224` in its shell. Check
window focus before accepting the launch result.

A component-only start without these flags keeps the
[existing static control](STATIC.md). An explicit `direct_surface`
value overrides launcher detection. Supplying only `stream_frames`
selects the TextureView comparison. Both paths
use the same six-second [licensed stereo excerpt](assets/NOTICE.txt) and
Activity. Streaming uses one software AAC decoder, one bounded
48-packet queue and a separate audio-priority writer. Only the writer
calls AudioTrack. HEVC rendering uses a separate worker and its frame
callbacks have a dedicated HandlerThread so delayed UI callbacks can be
distinguished from decoder stalls. TextureView updates still run on the UI
thread. No microphone or storage permission is requested.

The decoder tries to reserve 32,768 stereo frames ahead of the writer
before playback starts. A full queue or end of stream also releases the
wait. At 48 kHz the target covers 683 ms of decoder starvation. The queue
uses 192 KiB with typical 1,024-frame packets and at most 768 KiB for the
largest accepted blocks. This can add startup time. Compare ready_ms and
preroll with the writer's maximum poll gap and empty queue count.

On a fast output the writer keeps the requested buffer. A normal-mode
fallback uses at least the reported stereo minimum, capped by capacity.
Keep these measurements separate. A reserve cannot cover a writer thread
that is itself descheduled for longer than the output buffer.

## Build and check

Use the private local source and dependencies described in STATIC.md.
Run `bash clip.sh "$SOURCE"` only if the bundled clip is absent. Then run
`bash build.sh` and `bash test.sh`. The host tests exercise timestamp
alignment, delayed callbacks, missing and stale timestamps, underrun
deltas, buffer growth, content checks, APK signing and alignment. They do
not simulate the Android mixer.

Install this APK **once on a fresh RAM guest**. Each new build has a fresh
local test key. Use the UID 2000 guest command runner, distinct from the
recovery shell. Wait for install success before launching. A package
frozen during optimization may log a launch attempt without starting
the process.

```sh
cmd package install --user 0 /data/local/tmp/cinema.apk
cmd activity start -W --user 0 -n org.gorevival.cinema14/.Cinema --ei stream_frames 3072
```

Wait for the final `PacificCinema` result and allow the Activity to exit
before each additional run. If the main thread stalls, inspect both
Activity and framework logs. A launch response alone is insufficient.

| Test | Extra arguments to the same start command |
|---|---|
| Static, full predecode control | none |
| Conservative streaming reference | `--ei stream_frames 4104 --ez adaptive false` |
| Default trial with recovery | `--ei stream_frames 3072` |
| Lower buffer trial with recovery | `--ei stream_frames 2048` |
| Fixed-size trial | add `--ez adaptive false` |
| Normal performance mode request | add `--ez low_latency false` |

The stream runs at 48 kHz stereo PCM16. Requested 2,048 and 3,072 frames
correspond to 42.67 and 64 ms of PCM respectively. They are buffer sizes,
not measured output delays. The writer primes the negotiated buffer
before starting the playback clock. It requests Android's low-latency
performance mode unless disabled. Check the actual mode (1 = low latency,
0 = normal), capacity, threshold and buffer size in the log. On an underrun
it can grow from 2,048 to 3,072 then 4,104 frames with a 250 ms cooldown.
No buffer shrink takes place mid-clip.

## Interpret results

* `underruns_steady` is the change in AudioTrack's underrun count between
  playback-head positions 24,000 and 264,000. It reports -1 when either
  edge lacks a sample within 100 ms. Startup and drain are excluded.
  `underruns_before_drain` includes startup. Check `resize` events, `grows`
  and `final` before attributing a run to the requested size.
* `tail_us` estimates time remaining to present the newest submitted
  sample at the software sink. It subtracts the AudioTimestamp position
  extrapolated to observation time from the total frames accepted by
  AudioTrack. `head_lag_us` instead compares the playback head with that
  software timestamp. `queue_frames` is accepted frames minus the head.
  No acoustic or physical-output measurement is implied.
* The video clock uses AudioTimestamp when available and falls back to
  playback-head progress. `ts_paced` counts submissions using the former.
  `av_n` counts frame-render events from 0.5 to 5.5 seconds with a valid
  audio timestamp no more than 80 ms away. Timestamps are matched by the
  original monotonic event time even when callback delivery is delayed.
  Positive `video_minus_audio_us_p50` means video leads the software
  presentation clock. Check `av_abs_us_p95` for jitter and reject sparse
  coverage. With no valid samples the output is `n/a`. The static control
  logs a raw instantaneous estimate which can be stale after UI stalls.
* Streaming PASS requires all 180 submissions, at least 170 render callbacks
  and 160 TextureView updates, the entire decoded PCM stream accepted and
  drained, at least 285,000 playback-head frames and zero steady underruns.
  This does not establish A/V precision. Check `av_n`, `av_abs_us_p95`,
  `late`, and independent MDP scanout evidence. When comparing configurations
  require stable video and zero underruns first. Compare delays only for
  runs with matching actual mode, fixed effective size and good timestamp
  coverage. Repeat before selecting an operational setting.

## Prior measurements

On boot 149 the original static control decoded 288,768 stereo frames.
It submitted 180 video frames but observed just 127 renderer callbacks
and six texture updates. That run was incomplete. A separate remote
submix loopback run had zero underruns at 4,104 frames but 155 at 960.
The submix includes an input path and cannot establish this app's output
delay. On boot 150 Package Manager rejected Cinema startup as frozen.
Neither boot establishes the performance of this new streaming APK.
