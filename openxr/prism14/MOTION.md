# Optional Pacific BMI055 orientation experiment

Prism's default viewer has no motion source. The separate IMU runtime
reads a timestamped orientation from a small guest process. The three
Prism APKs, stock Android loader and runtime broker are unchanged.
Without a fresh calibrated pose, the IMU build keeps the initial fixed
view or holds the last measured orientation. It clears the orientation
tracking flags. It never reports tracked position.

## Evidence and limits

On the same Go EVT, two temporary Android 14 guests ran the reader in
observation mode. Both verified the BMI055 chip IDs, armed the gyro and
accelerometer and exited cleanly after three seconds. Counts below are
events read in consecutive intervals logged as 1,000 ms each.

| Guest run | Gyro | Accelerometer |
| --- | --- | --- |
| First | 1,005 / 999 / 1,001 | 996 / 997 / 996 |
| Second | 1,004 / 1,001 / 1,000 | 997 / 996 / 996 |

Both runs averaged about 1,002 gyro and 996 accelerometer events per
second. Neither reached calibrated tracking. The headset axes, calibration
sequence, delivery to the apps and in-headset response still need live
verification. The reader estimates rotation from the gyroscope, with a
gravity correction at low angular rates. Linear acceleration can disturb
tilt and yaw will drift. There is no magnetometer correction, prediction
to scanout, lens correction or timewarp.

## Build and host tests

Use a private copy and the [Prism build environment](README.md#host-build).
The reader additionally needs the patched Pacific kernel UAPI headers and
the RAM IMU probe. Set `SENSOR_UAPI` to the patched kernel's
`include/uapi/linux/oculus` directory. Set `IMU_PROBE_DIR` to the directory
containing `probe-imu.h` if it is outside `$REPO/platform/pacific/linux44`.
The reader uses that probe's volatile controls and register restoration
logic. Build the reader separately from the runtime.

```sh
./motion.sh --test
./motion.sh
USE_IMU=1 ./build.sh
./clients.sh
USE_IMU=1 ./verify.sh
python3 -B test_result.py
```

The host-only `--test` path needs just a C11 compiler. It exercises all
24 right-handed signed gyro axis mappings, an independently mounted
accelerometer, bias, pitch and yaw, tilt correction, ambiguous turns,
backwards timestamps, gaps and invalid packets. Synthetic inputs live
only in the host test. The other commands build `build/pacific-imu`,
`pacificxr14-imu.apk` and the usual clients, then check the packages and
generated tracking paths. Run `./build.sh` and `./verify.sh` without
`USE_IMU` to build and verify the original fixed viewer.

## Temporary guest integration

This is a dedicated RAM guest experiment. The sensor reader is separate
from the Android sensors HAL. The
[Zygote guest options](../../platform/pacific/linux44/ACTIVITIES.md#optional-bmi055-reader)
implement steps 1–3 below for a temporary image. The default profile leaves
the reader out. No changes to the installed OS or boot partitions are required.

1. Retain the two `oculus,minisensor` nodes for `bmi055-gyro@2` and
   `bmi055-accel@1` under `/soc/spi@7579000` on Pacific v1.1. They use the
   existing 4.4 minisensor SPI and miscfifo drivers. Skip other boards.
2. Stage the verified, root-owned reader under the guest's /linkerconfig.
   Give UID/GID 1000 access to `/dev/bmi055-gyro` and `/dev/bmi055-accel`
   with mode 0600. A guest with a private device namespace also needs both
   nodes mounted there. Keep raw devices inaccessible to APKs.
3. Register a single guest service as UID/GID 1000 with no supplementary
   groups or new privileges. Start it after device enumeration and logging.
   Use `--observe` for the three-second rate test. Use `--calibrate` on
   a separate run for supervised tracking. Never run concurrent sensor
   owners. SIGTERM requests disarm and register restoration. An abrupt
   reboot can interrupt cleanup.
4. Follow the [guest installation procedure](README.md#on-the-temporary-guest)
   with `pacificxr14-imu` substituted for `pacificxr14-check`. Both variants
   use the same package ID. Use a fresh guest to return to the fixed viewer.

In calibration mode the reader checks peer credentials on a local Unix
socket against the three Prism package directory owners. Each client checks
the reader UID and requests a fixed-size pose packet. The protocol has no
sensor control or pose injection command. This assumes the diagnostic
packages come from trusted builds. Package ownership alone does not verify
signatures. The reader and fusion module use GPL-2.0-only. The runtime
uses GPL-3.0-only. The shared packet definition uses MIT.

## Supervised calibration

Watch the guest's `PacificIMU` logs. Hold the headset level facing forward
for one second. For each prompt, move smoothly through about 25–40 degrees,
then hold still until the next prompt.

1. Phase 1 asks for a nose-up tilt. Keep the headset level side to side.
2. At phase 2 return to the initial level direction.
3. At phase 3 turn left while remaining level.
4. At phase 4 turn back to center. Phase 5 indicates calibration succeeded.

The reader derives right and up from those two signed turns, rejects
ambiguous or nonorthogonal axes and checks pitch against gravity. Correct
turn direction matters. No absolute heading sensor verifies left versus
right. Calibration is volatile and restarts after a stream discontinuity.

Check for `PacificXR XR_MOTION peer=1 phase=5 tracked=1` with advancing
sample counts and changing quaternions. Only samples from both streams
aged at most 25 ms can enable orientation tracking. Verify yaw, pitch and
roll in the headset, checking that the scene stays still as the viewer
moves. The existing `result.py` checks rendering and window submission
independently of tracking.
