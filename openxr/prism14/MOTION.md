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
second. The observation runs only establish event rates. The Pacific
v1.1 BMI055 mount maps chip XYZ into headset right, up and back using
the signs (+, −, −). The stock Pacific nominal calibration and one Go's
two factory matrix formats agree on those signs. Earlier stationary
captures with raw acceleration around (−35, −974, −63) counts corroborate
the up axis. Verify signs by turning the headset during every bring-up.

The reader uses 2,000 degrees/s at full gyro scale and 1,024 counts/g,
as in the Pacific BMI055 driver. It applies the row-major rectification
matrices after subtracting sensor offsets. Only the accelerometer uses the
factory constant offset, in m/s². The reader measures gyro bias at startup.
The low-rate gravity correction cannot distinguish sustained acceleration
from tilt. Temperature changes and lost samples can cause yaw drift.
This experiment has no absolute heading or optical position reference.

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
python3 -B test-unit.py
./motion.sh
USE_IMU=1 ./build.sh
./clients.sh
USE_IMU=1 ./verify.sh
python3 -B test_result.py
```

The nominal host-only `--test` path needs just a C11 compiler. It covers
automatic calibration, noise rejection and reacquisition. It exercises all
24 right-handed signed gyro axis mappings, an independently mounted
accelerometer, bias, pitch and yaw, tilt correction, ambiguous turns,
backwards timestamps, gaps and invalid packets. Synthetic inputs live
only in the host test. The other commands build `build/pacific-imu`,
`pacificxr14-imu.apk` and the usual clients, then check the packages and
generated tracking paths. Run `./build.sh` and `./verify.sh` without
`USE_IMU` to build and verify the original fixed viewer.

### Private per-headset build

For this Pacific BMI055 board you can supply the headset's own
`imu_calibration_v01.json` via an absolute path. Python 3 validates a linear
profile with a translation-only IMU placement and a compatible mount. A bad
profile stops the build. The compiler receives only the acceleration offset
and two rectification matrices, plus an optional thermal curve. Keep the resulting binaries and RAM image
private, and use them only with the headset that supplied the profile.

```sh
IMU_PROFILE=/absolute/private/path/imu_calibration_v01.json ./motion.sh
```

To compensate for temperature, additionally set `IMU_THERMAL` to the
absolute path to the matching `imu-temp-calibration.json`. The build
checks that the two profiles have the same serial number and omits it
from the generated code. The reader smooths the gyro temperature byte,
interpolates each axis' factory bias curve and subtracts only its change
since startup. Temperatures outside the table use the closest endpoint.

Record the SHA-256 printed by this build and supply it as
`--imu-reader-sha256 "$EXPECTED_SHA256"` when staging the guest. Omit
`IMU_PROFILE` for a portable nominal build with zero factory offset.
The reader writes no calibration data to the headset.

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
   a separate run for stationary startup. Never run concurrent sensor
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

## Stationary calibration

Set the headset down facing forward before launch. After 150 ms of warmup,
the reader waits for at least one second of quiet gyro and gravity samples.
Phase 5 requires valid sensor input and a stable bias estimate. The
measured vertical initializes tilt. The starting heading defines local
forward. A fresh 25 ms limit applies independently to both sensors.
Duplicate or regressing timestamps, gaps longer than 25 ms and kernel
suspend fences invalidate tracking. After successful calibration, phase 6
preserves bias and orientation but suppresses the tracked flag until 32
continuous gyro samples have fresh gravity data. Heading changes during
the lost interval cannot be recovered.

After startup the reader integrates every sample, including slow turns.
Only bias estimation uses a filtered window. Each window contains five
blocks of 200 samples (about one second in total). For each axis, the
reader averages the three central block means. Comparing all five with
this estimate distinguishes stable vibration from sustained motion.
The reader rejects inconsistent sampling, strong motion, abnormal gravity,
excessive variation between blocks, and a mean residual of at least
one raw gyro count (about 0.061°/s). The log records the last decision
and the root-mean-square spread of block means in raw units. Spread and
residual values refer to the last completed window.
Each accepted update applies 30% of the observed error. A turn slower than that
threshold can look like drift. No gyroscope-only method can disambiguate
a steady heading change from a constant bias. The host test checks a
0.10°/s yaw turn and a separate 0.03°/s injected stationary error. Compare
the actual drift across matched stationary runs using the logged
quaternion, elapsed samples, temperature and number of accepted trims.

## Supervised calibration

For a separate axis check, a diagnostic guest can launch the reader with
`--supervised` in place of `--calibrate`. This path learns the axes from
the guided movements independently of any factory profile.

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

### Temporary Monado service

Use `IMU_MONADO_SERVICE=1` only in a disposable guest after verifying
the local Monado runtime APK and signer. This admits the UID owning
`org.freedesktop.monado.openxr_runtime` to the fused pose endpoint.
Service access is independent of the Monado profile test and hello_xr.
Directory ownership by itself cannot authenticate a production service.
