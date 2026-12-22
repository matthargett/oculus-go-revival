# Optional direct SurfaceView comparison

This test isolates one dependency on the Activity UI thread. The decoder
submits the packed movie to a SurfaceView layer. It needs no per-frame
TextureView update or UI transform. SurfaceFlinger, composition and physical
scanout are still required. There is no claim of a hardware overlay path,
zero copies, working speakers, XR pose tracking or sustained high-resolution
decoding.

## Run one comparison

Build and verify as in [README](README.md). Install this APK once on a fresh
Android 14 Pacific RAM guest. The package name matches the control and the
local build key changes on every build. From the guest's UID 2000 runner,
launch one trial, wait for the Activity to finish, then launch the other.

```sh
cmd activity start -W --user 0 -n org.gorevival.cinema14/.Cinema --ei stream_frames 3072 --ez direct_surface true --ez frame_samples true
cmd activity start -W --user 0 -n org.gorevival.cinema14/.Cinema --ei stream_frames 3072 --ez frame_samples true
```

Both use the same HEVC/AAC clip, software decoders, 48 kHz streaming
AudioTrack, clock, buffer policy and 60 Hz window preference. Keep options
identical apart from `direct_surface`. Repeat with reversed order to check
for warm-up. Omit `frame_samples` to avoid 180 log rows after playback.
The direct trial always records a summary. On TextureView the extra
instrumentation requires `frame_samples`. With no extras, the original static
TextureView control still runs. Direct mode defaults to 3,072 frames and
rejects 0. It also accepts 2,048 and 4,104.

## Check both eyes and cadence

* The movie has 180 distinct presentation times from 0 through 5,966,666 µs.
  Each 384 × 216 eye includes the encoded black margins. In a 2560 × 1440
  landscape window the child layer is 2560 × 720 at (0, 360), left eye first.
  In the Go's 1440 × 2560 portrait window it is 720 × 2560 at (360, 0).
  A clockwise 90° codec rotation places the left image in the upper half.
* Check the logged window, surface geometry, rotation request and decoder
  output format. Verify the actual orientation through each lens or in a
  known-orientation composed capture. Expect one upright moving picture per
  eye, with distinct parallax. The measurements cannot verify stereo order.
* The app and mode rates reported by Android can be overridden. Check
  physical MDP present/vsync counters separately. A 30 fps source on a fixed
  72 Hz panel has a 2.4 refresh average and cannot hold each frame for the
  same number of refreshes. A requested 60 Hz alone establishes no mode change.
* Backgrounding ends playback. The direct worker owns the codec. On layer
  destruction the Activity interrupts the worker and waits until codec
  teardown completes before returning the holder to Android. The worker
  never releases the holder's Surface or waits for the UI event loop.
  A hung native codec release could still delay Activity teardown.

## Read the PacificCinema logs

`movie first_submit` records the first successful timed release. `movie first`
and `movie last` add the callback evidence available after teardown. The
`open_ns` reference is monotonic stream-open time. Event offsets are µs
from that point. `input_us` marks return from the first compressed input
queue, `output_us` the first observed uncompressed decoder output,
`release_us` and `returned_us` bracket the release call, and `target_us` is
the actual timestamp passed to it. `rendered_us` is MediaCodec's timestamp.
`callback_us` is when the callback thread received the event. Missing
events remain unavailable.

`movie path` counts decoded, released and matched events by exact PTS.
Gaps above 50 ms and median and p95 intervals use the codec's render
timestamps. Callback lag measures the delay between that timestamp and
notification. It can be negative. The separate `late` count includes
releases whose target was already more than 33.333 ms behind the audio
clock. The expected first-to-last span is about 5.967 s.
`texture=-1` marks an inapplicable TextureView count.

`CODEC_COMPLETE` requires 180 matched, ordered callbacks without duplicates,
a drained callback thread, the existing software audio drain and zero
observed steady-state underruns. It does not guarantee smooth playback.
A missing callback makes this result inconclusive even if a frame appeared.
A complete sequence can still be late or have large gaps. A UI stall may
delay Activity exit even when decoding progresses. Always check physical
output independently. The TextureView control retains its original,
less strict PASS thresholds, so compare the measured values directly.

## Compare one composited frame to the source

Capture only while the movie has window focus. Store the raw 16-byte
header RGBA/RGBX output of the guest's screencap privately. From this
directory, use the same FFmpeg as the clip checks.

```sh
python3 -B movie-check.py assets/cinema.mp4
python3 -B movie-check.py assets/cinema.mp4 "$RAW"
```

The first command exercises a known reference and three invalid views.
The second rotates a portrait capture into headset coordinates, crops
the 2560×720 side-by-side presentation, downsamples to 192×54 and
checks the closest of the 180 reference frames in grayscale. Each eye
has to match its own source better than the other by at least 0.4 and
stay within seven mean gray levels. These thresholds are specific to
this excerpt. A match demonstrates the orientation and separation of
one composed frame. It cannot establish sustained cadence or optical
quality. A capture during playback can also disrupt frame delivery.

## Result on Pacific EVT

The Go matched all 180 PTS values at 2,048 and 3,072 audio frames in
two separate six-second plays. Each had one long interval between render timestamps
(118.6 and 106.7 ms respectively). The software primary reported mode 1
and drained 288,768 stereo frames each time. Neither needed buffer growth.
A composited 1440×2560 capture with the larger buffer was closest to source
frame 118 after rotation. Adjacent frames had similar grayscale scores. At smaller buffer size the median estimated
queue tail fell from 118.3 to 97.0 ms. No physical output was connected.

For the 72 Hz guest, use the smaller streaming buffer to repeat this
result. Allow at least a second after playback ends before restarting.

```sh
cmd activity start -W --user 0 -n org.gorevival.cinema14/.Cinema --ei stream_frames 2048 --ez direct_surface true
```

After launching Dawn, starting Cinema at 2,048 frames logged three early
underruns. Its buffer grew to 3,072 and the steady window had none. A
second handoff starting at 3,072 had zero underruns and 19 late video
releases. All 180 callbacks matched in both cases. Prefer 3,072 when
switching between applications and inspect lateness and underruns in
addition to the completion marker.
