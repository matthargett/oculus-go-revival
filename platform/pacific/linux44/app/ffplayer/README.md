# Everest software decoding and AudioTrack timing

This diagnostic isolates CPU decoding and GLES upload cost from browser
transport and XR composition. It reads the original 4300×4300 AVC/AAC
file, draws its two eye regions side by side on a 1280×720 SurfaceView
and writes the original decoded 48 kHz stereo track to AudioTrack. The
preview is intended for timing. It omits head tracking and lens correction.

## Build

Build the static ARM64 FFmpeg objects as in the [original stream recipe](../../../../../browser/pacific/samples/ORIGINAL.md).
Use the same FFSRC, FFBUILD and TOOL, plus ANDROID_JAR for API 34 and
BUILD_TOOLS for the matching SDK tools. Keep all binaries, keys and assets
private. No codec configuration or system files need replacing.

```sh
out=$(mktemp -d)
bash build.sh "$out"
```

Use `stage.py --everest` and `stage.py --verify --everest` in the samples
directory to prepare and verify the MP4. In the isolated Linux 4.4 activity
lab stage OriginalCPU.apk and everest.mp4 read-only under
`/data/local/tmp/apks`. Invoke `sh run` as guest shell UID 2000 with the lab
watchdog. The default window is eight seconds. Inspect both RESULT lines,
audio head and underruns, lag and FAIL records. A GL buffer swap measures
a submission, with no assurance of actual display scanout.

## Pacific RAM boot 261

Three Kryo frame threads produced the first video frame after 952.4 ms.
The timing window ran for 8190.4 ms after startup. FFmpeg returned 69 video
frames, 20 swapped and 48 were discarded before upload. The last frame
crossed the measurement deadline. Decode time of 8506.6 ms includes first
frame startup. Upload, draw and swap took a cumulative 316.5 ms.

The audio decoder produced its first output after 18.2 ms, wrote 381,952
stereo PCM frames, and the AudioTrack playback head reached 380,160 with
zero reported underruns. There was no acoustic measurement. The video
fell 3.083 s behind audio at 7.094 s, even after skipping non-reference
decodes and three of every four late uploads. These data demonstrate a
throughput limit. Do not use this diagnostic as a synchronized XR player.
