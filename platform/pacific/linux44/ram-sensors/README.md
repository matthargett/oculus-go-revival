# Android sensor access on the Pacific RAM guest

The private fused orientation endpoint gave Android apps no default
accelerometer or gyroscope. This optional adapter offers both through
the stock Android 14 SensorService. It keeps one owner of the BMI055
devices. The calibrated reader forks before opening any hardware.
Its child receives rate-limited samples through an inherited Unix
packet socket and registers HIDL `ISensors/default`. There is no new
public socket. The ordinary Android event queue remains responsible
for public app access. This is an offline permissive lab configuration.
It needs production service isolation and policy before deployment.

## Data contract

Both signals use native portrait display axes. The reader maps the
calibrated head frame to (up, −right, back) so the Android/Cardboard
driver's transform recovers (right, up, back). Accelerometer units
are m/s² and gyro units are rad/s. The gyro includes live bias and
optional thermal compensation. Accuracy stays unreliable until gyro
calibration completes. Samples use IRQ time converted to the elapsed
realtime clock. The service offers up to 200 Hz and immediate delivery.
No FIFO, injection, direct channel or wake-up sensors are advertised.
The hardware still samples at approximately 1 kHz for fused tracking.
An unresponsive Android client cannot block the private fusion loop.

## Reproduce

Use only the temporary [activities guest](../ACTIVITIES.md) with
software audio and KeyMint. Supply the verified LineageOS 21 Sailfish
framework and vendor images, `dissect.extfs`, `unsquashfs` and NDK
30.0.16248370. Set `TOOL` to the LLVM toolchain bin directory. From
the repo root, with `OUT` outside the checkout and initially absent,
run the following commands.

```sh
hal=platform/pacific/linux44/ram-sensors
bash "$hal/build.sh" "$FRAMEWORK" "$VENDOR" "$OUT"
cc -std=c11 -Wall -Wextra -Werror -Wno-unused-function -Iopenxr/prism14 \
   "$hal/test-feed.c" -lm -o "$OUT/test-feed"
"$OUT/test-feed"
IMU_SENSOR_HAL=1 bash openxr/prism14/motion.sh
```

Use the [reader's usual calibration and UAPI inputs](../../../../openxr/prism14/MOTION.md).
Include `--sensor-hal "$OUT"` with `--imu-calibrate`, the exact
`--imu-reader` binary and its `--imu-reader-sha256` digest. The builder
adds the sensor declaration to the pinned RAM-only ODM manifest. Leave
both options disabled in non-sensor runs. Never use this declaration
without a running calibrated reader or service discovery may block.

The build fetches and verifies Android 14 headers and extracts just
two platform libraries for linking. The [reference HIDL adapter](https://android.googlesource.com/platform/hardware/interfaces/+/refs/heads/android14-release/sensors/1.0/default/Android.bp)
lists Apache-2.0 for its source. Keep the exact donor binary and all
images local. The adapter can also be supplied as an already extracted
`android.hardware.sensors@1.0-impl.so` in place of the vendor image.
Both paths verify the adapter digest. No Pixel sensor driver is used.
This bridge depends on the pinned arm64 platform ABI and libc++ layout.

Check for `PacificSensors ISensors/default status=0`, probe both defaults
and verify advancing data in a foreground Android app. Optical fit,
physical rotation signs and third-party app behavior need their own
tests. Sensor availability alone cannot provide a lens profile.

Boot 242 delivered 402 acceleration events at 199.96 Hz and 402 gyro
events at 200.12 Hz to the foreground NDK event queue. All timestamps
advanced, and all samples were finite. Mean acceleration magnitude
was 9.8207 m/s² and mean gyro magnitude was 0.0058 rad/s. Maximum
observed event ages were 32.698 and 32.663 ms during cold launch.
SensorManager returned both defaults while PackageManager reported
neither feature. The follow-up guest also declares the two features
under the optional activity profile.
