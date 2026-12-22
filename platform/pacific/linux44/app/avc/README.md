# Distinguishing guest codec failures from browser failures

This ephemeral Android 14 diagnostic app opens audio and video tracks
independently with MediaExtractor and MediaCodec. For each available
track it collects up to nine PCM buffers or three SurfaceTexture latches.
The external texture is sampled with the producer transform in a 32×16
GLES pbuffer. The two hashes are region checks, not eye projection or
frame-rate measurements. Audio is decoded and measured without playback.

## Prepare a private build

Set ANDROID_JAR to the API 34 jar and BUILD_TOOLS to an Android SDK build
tools directory. Install JDK 17, unzip, shasum and FFmpeg with libx264.
Use the ZIP and Everest from the [pinned browser setup](../../../../../browser/pacific/samples/README.md),
at least the first 4 MiB of the original Sloths SBS MP4 linked from
`layers-samples/eqrt-video.html` and a local copy of Bunny-1080p30-FullTB.mp4
as a separate 1920×2160 AVC control. Use a fresh output directory outside
source control. Keep all media and both the APK and its signing key private.

```sh
out=$(mktemp -d)
bash assets.sh "$out" /path/samples.zip /path/everest.mp4 /path/sloths.mp4 /path/Bunny-1080p30-FullTB.mp4
bash build.sh "$out"
```

Stage OriginalMedia.apk and the same original everest.mp4 under
`/data/local/tmp/apks` in an isolated guest. Execute `sh run` as guest
shell UID 2000 from the activity lab with the normal host watchdog.
The dump is diagnostic. Inspect FAIL and RESULT lines even on exit 0.
The script makes no changes to Android codec configuration.

## Pacific RAM boot 261

| Source | First PCM (ms) | First external texture (ms) |
| --- | ---: | ---: |
| Everest 4300×4300 top/bottom | 232.67 | configuration rejected |
| Sloths 3840×1920 side by side, unmodified prefix | 200.35 | 1073.85 |
| Sloths stream copy | 164.02 | 985.77 |
| WebXR Bunny VP8/Vorbis 960×1080 top/bottom | 248.94 | 265.86 |
| Mono control from one eye of Everest | 719.56 | 721.92 |

The AVC implementation was c2.android.avc.decoder. Original Sloths latched
at 0, 33,366 and 66,733 µs, with first RGB hashes 8e5b7fa1 and 5e4a8664.
Everest reached decoder configuration but failed with BAD_VALUE. This is
independent of any missing Chromium AVC/AAC demuxer. See also the direct
[Venus check](../../VENUS.md).

The additional local 1920×2160 Bunny stream copy decoded video at 664.75 ms
but produced no PCM in this trial. Its initial presentation timestamp was
−2.234 s after seeking to the preceding keyframe. The build recipe now
normalizes timestamps for this auxiliary control, pending a device retest.
This does not affect the bundled WebXR Bunny, Sloths or Everest assets.
