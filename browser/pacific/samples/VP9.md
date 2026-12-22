# Diagnosing the Everest media-layer sample

The sample's first choice is a 38,006,047-byte MP4 containing 4300 × 4300
H.264 High video and 48 kHz AAC-LC stereo audio. There is no VP9 track.
The first error on ChromePublic 162 is a stream selection failure.
Chromium [ends initialization when no usable stream remains][demux].
Its [codec support checks][support] can exclude H.264 and AAC at build
time. The test records the browser's answers separately from Android's
codec list.

On a Pacific 4.4.302 RAM boot with Android 14, `canPlayType` returned
an empty string for AVC and AAC. Media Source Extensions rejected both.
VP9 Profile 0 and Opus returned `probably`. MediaCapabilities predicted
smooth VP9 playback with `powerEfficient: false`. A muted, same-origin
test in the same browser tab gave these single-run results.

| Input | Result | Time from setting up playback |
| --- | --- | ---: |
| Original MP4 | No supported streams, 0 decoded | 226.8 ms |
| 640 × 640 AVC/AAC MP4 | No supported streams, 0 decoded | 40.9 ms |
| 1440 × 1440 VP9/Opus MP4 | First video frame callback | 219.3 ms |
| 1440 × 1440 VP9/Opus WebM | First video frame callback | 150.2 ms |

The small AVC control removes the original dimensions as a sufficient
explanation. The MP4 remux of the VP9 and Opus streams isolates container
support. DevTools reported VpxVideoDecoder and OpusAudioDecoder, with
both platform flags false. Android listed only software decoders from
Codec2 and OMX.google. These accepted 1440 × 1440 at 30 fps in their
capability tables and rejected 4300 × 4300. The stock Android 7.1 Go
image separately declares OMX.qcom.video.decoder.vp9 with a 3840 × 2160
limit. Its presence there cannot make this browser accept AVC/AAC.

## Repeat the control

Keep all assets and generated APKs private. After staging the pinned
archive, dependencies and Everest movie, use FFmpeg with libx264,
libvpx and libopus. This opt-in build packages three additional controls
and preserves the original URL and archive pin. The VP9 transcode keeps
the original 360° top/bottom layout, 1440 × 720 per eye at 30000/1001 fps.
The small MP4 uses a stream copy of the first three seconds.

```sh
python3 -B stage.py --verify --everest
bash make-vp9.sh
PACIFIC_VP9=1 bash build.sh
bash test.sh build/samples.zip build/everest.mp4
node --test controls.test.mjs cdp.test.mjs codec-probe.test.mjs
```

Follow [the RAM-only automation procedure](AUTOMATION.md) with these
arguments inside the disposable guest.

```sh
/system/bin/sh /data/local/tmp/apptest/launch.sh --layers --everest --media-binding
```

Then use the host command with enough time left for two immersive
sessions. The observer only selects the labelled transcode on the two
media-layer pages. The [WebGL sample][legacy] can disable a ready video
when the asynchronous XR support check finishes. The control waits for
that check before dispatching the normal media selector change. It never
overrides the button's disabled state.

```sh
VARIANT=everest-vp9 PACIFIC_CODEC_PROBE=1 node cdp.mjs \
  webgpu/media-layer-sample.html layers-samples/media-layer-sample.html
```

A `control-only` result is excluded from the default media matrix. The
runner continues to the next page and exits nonzero for missing evidence.
Require an active native equirect layer in the session, at least 15
completed immersive callbacks and three seconds of advancing video
after creation. The `video.layer.presented` count includes only observed
video frame callbacks with a fresh presentation index and timestamp
while that exact layer is active. Inline preroll, another layer and
decoder activity alone cannot pass. Hidden browser documents may suppress
video callbacks. A zero count leaves presentation unverified. Browser
callbacks cannot establish panel scanout, physical sound or stereo
alignment.

[demux]: https://github.com/chromium/chromium/blob/b8b3d567f935b5119cf60ac377e3b9cfcc8bc657/media/filters/ffmpeg_demuxer.cc#L1528-L1536
[support]: https://github.com/chromium/chromium/blob/b8b3d567f935b5119cf60ac377e3b9cfcc8bc657/media/base/supported_types.cc#L162-L211
[legacy]: https://github.com/immersive-web/webxr-samples/blob/6d548461574f733e2d0578deb32b6f0387735dab/layers-samples/media-layer-sample.html#L84-L119
