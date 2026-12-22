# Google Cardboard motion smoke test

This arm64 test asks Google's Android HeadTracker for 120 poses in
landscape-left orientation. It pauses the tracker, resumes and repeats.
A run passes with 120 finite unit quaternions per interval and more
than 60 orientation changes in each. A static identity response fails.
The test uses the SDK's Android sensor readers and sensor fusion directly,
with no private pose connection, injected motion or camera permissions.

Use the [verified Android 14 sensor guest](../linux44/ram-sensors/)
and the [Monado APK toolchain](../monado/). Set `CARDBOARD` to a local
checkout of [googlevr/cardboard at 8bd424da](https://github.com/googlevr/cardboard/tree/8bd424da7f1e399255a1b6e7c02be8e281ecc974).
The build checks the source digest and compiles unmodified SDK sources.

```sh
bash build.sh
```

Keep the resulting diagnostic key and APK local. Install the APK as
`/data/local/tmp/apks/cardboard.apk` through the private guest runner
and invoke `run.sh`. Inspect `GoCardboard`, `CardboardSDK` and
`PacificSensors` in the guest logs. A stationary result exercises
sensor discovery, callbacks, fusion and pause/resume. It cannot
establish angular accuracy during motion, eye calibration or rendering.
The neck-model output is intentionally ignored on this 3DoF device.

## Boot 244

A separate app used the standard gyro fallback and both public
sensor queues. The guest advertised both hardware features. Cold
launch took 956 ms. The SDK returned 120 finite unit orientations
per run, with all 119 consecutive pairs differing in each run.
Maximum absolute squared-norm error was 5.96 × 10⁻⁸. The gyro
deactivated during pause and reactivated for the second run.
The headset stayed stationary during both intervals.
