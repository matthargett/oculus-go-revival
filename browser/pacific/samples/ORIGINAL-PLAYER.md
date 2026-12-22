# Sending the original AVC samples to a WebXR media layer

Use the instrumented local server in [ORIGINAL.md](ORIGINAL.md) and
the standard loopback sample procedure. These controls run only in a
single pinned sample document with the lab browser permission. Keep
results separate from the official matrix. The server, browser and
runtime still run on the Go. The host launches and observes them.

Use the full unmodified Everest file and either the documented Sloths
prefix or its full source. The first eye of Sloths is the mono control.
There is no separate mono H.264 version in these sample pages. Do not use
the Bunny substitution or the VP9 transcode flags.

For the smaller frame transport, launch the server with these extras.

```sh
--ez everest true --ez originalMedia true --ez referenceMedia true --ei mediaThreads 4 --ez packetMedia true --ez compactMedia true
```

From the samples directory, run one test at a time.

```sh
export PACIFIC_ORIGINAL=1 PACIFIC_COMPACT=1 PACIFIC_XR_SETTLE=1
PACIFIC_MOVIE=sloths node cdp.mjs webgpu/media-layer-sample.html
PACIFIC_MOVIE=mono node cdp.mjs webgpu/media-layer-sample.html
PACIFIC_MOVIE=default node cdp.mjs webgpu/media-layer-sample.html
```

The player recognizes two specific sources. It feeds checked I420
planes and stereo PCM to VideoFrame and AudioData on a MediaStream.
The original page still requests the session and supplies the video
element to XRMediaBinding. The Sloths controls change the selected
layout to 180° side-by-side or mono. The default option keeps Everest
360° top/bottom. The mono control crops the first eye before display.
The full-size coded surface still contains both eyes. Do not infer
output resolution from the source metadata.

For a separate clock trial, add `--ez nativeAudio true` and set
`PACIFIC_NATIVE_PCM=1` together. The browser mutes its local track.
The server then owns playback and reports the actual AudioTrack head.
The PCM counter in JS measures received samples only. With live
timestamps, use lastPts and audioPts to assess media progress.
HTML currentTime measures the live stream and can advance through a
freeze. The decoder socket has no knowledge of panel presentation.

A hidden Android tab may stop video when Chrome enters XrHostActivity.
Compact controls request a temporary DevTools focus override. Use
`PACIFIC_NO_FOCUS=1` to omit it. The harness restores the override
at exit. It also navigates away before repeating the same URL to
avoid reusing an old Exit VR button. Check video.layer.active,
video.layer.presented, original.visibility, source PTS, sample count
and callback progression. The harness rejects a session with no
in-layer callbacks even when the XR frame loop is running.

This is a sample-specific diagnostic. It does not install a different
decoder in Chromium. It does not support seeking or promise real-time
delivery. The performance cost includes software decode, scaling,
loopback transfer and browser copies.
