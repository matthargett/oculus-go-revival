# Go Cinema Android 14 software playback probe

The original Cinema player relies on VrApi surfaces on Android 7.1. This
Android 14 diagnostic uses a regular Activity, one HEVC MediaCodec output
Surface feeding a TextureView, and an AudioTrack containing the decoded
six-second PCM clip. It requests 60 Hz for 30 fps. It is a fixed stereo
screen with no lens distortion correction, head tracking, asynchronous
reprojection or external file picker.

## Private offline build

Use the signed Android 14 software guest with the software media profile.
The APK requests no permissions. It checks for the Pacific lab kernel,
the default audio stub and no physical PCM device. Keep generated movie
files and APKs out of source control.

Use a local copy of the Sunflower 1080p30 stereo above/below MP4 named
`bbb_sunflower_1080p_30fps_stereo_abl.mp4` in the original distribution.
The script checks the source digest. The film places the left eye on top.
See [the source and license notice](assets/NOTICE.txt) for attribution.
This excerpt is 60 to 66 seconds. Each 320 × 180 eye has 32 horizontal
and 18 vertical pixels of padding per side. The packed 768 × 216 image
maps to one 16:9 video per eye, with the left eye first. The Activity
rotates the whole packed frame clockwise on the portrait Go panel.

Set JAVA_HOME, ANDROID_JAR and D8_JAR, put Android build tools and zip
on PATH, and use FFmpeg 7.1 with libx265 and AAC. Override FFMPEG if needed.
Run the following commands in this directory.

```sh
bash clip.sh "$SOURCE"
python3 -B verify.py
bash build.sh
aapt dump permissions cinema.apk
```

Builds use a new disposable signing key. Install on a fresh RAM guest.
Stage the APK in the guest and use its UID 2000 command runner.

```sh
cmd package install --user 0 /data/local/tmp/cinema.apk
cmd activity start -W --user 0 -n org.gorevival.cinema14/.Cinema
```

## What to check

The Activity logs under `PacificCinema` once per 30 queued frames, then
finishes. The host check decodes 180 frames, checks that the eyes differ
and move, and checks both audio channels. Device counters distinguish
codec output submission, frame-render callbacks and TextureView updates.

The AudioTrack playback head paces timed video release. When a valid
AudioTimestamp is available, the app estimates video PTS minus the
audio position extrapolated to the codec callback's monotonic timestamp.
Positive values indicate video ahead. `first_head_ms` measures time from
AudioTrack.play to first observed progress, including polling delay.
`late` counts submissions more than one frame behind the playback head.
Neither quantity measures acoustic latency. This guest has a software
sink. A missing timestamp is logged as unavailable. The six-second
prebuffer avoids concurrent AAC decoding and cannot establish sustained
playback at movie resolution.

PASS requires all 180 frames submitted, at least 170 renderer callbacks,
160 TextureView updates and 285,000 playback-head frames. It does not
prove physical scanout. Check MDP counters and the through-lens image
independently. The app stops on pause and starts fresh on a new launch.
