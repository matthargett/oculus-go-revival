# Monado IPC in the Pacific RAM guest

The original shader and pose probes leave every client in the old runtime.
This experiment replaces the system runtime entry with the arm64 Monado
IPC client. Its APK supplies the Java bridge and hosts a bound service
running Monado's own device prober, display compositor and IPC server.
Clients keep their own graphics devices. The server imports the client's
Android hardware buffers and owns the overlay surface. The stock Android
loader discovers the library through the existing ODM manifest.

This integration targets a disposable 72 Hz guest with 2560×1440 logical
landscape output. It uses the Go v6 lens mesh, a nominal 63.5 mm IPD and
the existing calibrated system IMU daemon. The service checks the UID of
the daemon and reads poses on a dedicated thread. The driver has no
position tracking or controllers. On stale data it retains the last
orientation and drops the tracked flag.

The service uses Monado's relation history to estimate angular velocity
from successive independent fused poses. It extrapolates orientation to
the requested time for up to four 72 Hz periods from the last gyro
timestamp. Both IMU streams must still be at most 25 ms old. Resets,
invalid packets and data gaps clear the history. A request before the
latest sample or beyond the supported horizon receives no extrapolation.
The orientation provider leaves the position untracked at the seated origin.

An isolated self-test checks a known rotation at 1 rad/s, 40 ms ahead,
and rejects single-sample, stale, reset and out-of-window predictions.
Only the real pose socket feeds the HMD. The PacificHMD counters count
callbacks across the headset and both eye poses, including compositor
requests. beyondTwo counts successful predictions beyond the original
two-period cutoff. Neither this test nor fixed-head captures measure
dynamic tracking accuracy or motion-to-photon latency.

## Pose socket recovery

The reader keeps a single request outstanding. An interrupted poll
continues with the remaining time in the original 50 ms budget.
A lost connection clears prediction history. After a live stream,
the reader waits 2 ms to reconnect and doubles that delay for
consecutive failures up to 200 ms. It starts at 200 ms if the
service has never supplied a fresh pose. The 25 ms freshness gate
is independent of the time spent waiting.

Inspect the PacificHMD reconnect reason and counters in the service
log. The errno value can be stale on timeout, hangup or a short
read. Use the reason first. Compare the number of tracked calls
with the total at successive snapshots. A fresh packet count alone
does not show whether a caller waited too long between packets.

## Private build

Use the pinned [Monado source](https://gitlab.freedesktop.org/monado/monado/-/commit/1f117617d2589fe9d6e163f94cca8df5a3df3edd).
The script extracts a clean archive, patches only that copy, generates
the lens header and builds both halves together. The CMake Android driver
target in this copy uses the Pacific HMD instead of phone Cardboard.
The Android graphics compositor stays enabled. The separate sampler
patch bounds the compute pipeline layout that Monado builds on startup.

Use CMake 3.31, Ninja, Python 3 with Jinja2, glslangValidator, NDK r30,
JDK 17 and the Android 34 platform and build tools. Set MONADO,
ANDROID_NDK_HOME, JAVA_HOME, BUILD_TOOLS, ANDROID_JAR, PACIFIC_MESH and
REPO (this checkout; the lens step reads it) to absolute paths. The
platform directory must include framework.aidl.
Use a private directory outside this checkout for OUTPUT and a local
Eigen 3.4 source tree for EIGEN.

```sh
cmake -S "$EIGEN" -B "$OUTPUT/eigen" -DBUILD_TESTING=OFF
export EIGEN3_DIR="$OUTPUT/eigen"
bash build.sh "$OUTPUT"
```

The two output files are libpacificxr.so and monado-service.apk.
Keep both, the signing key and all calibration data local. The key
has a public development password and is unsuitable for release.
Verify the two output hashes and supply them to the activity guest's
lineage_lab.py via `--monado-dir "$OUTPUT" --monado-sha256 CLIENT_SHA APK_SHA`.
It places both verified files together in the read-only /data/pacific-openxr
mount. Changing either requires restaging both. The APK doubles as base.apk for the client class loader
because the runtime library lives outside the APK install directory.

## Scripted input for profile training

`PACIFIC_SIM=1` builds a variant whose driver can present a moving head
position, Touch controllers and hands from a script, switched with a mode
file under `/data/local/tmp/apptest/` or with one system property. The
file is for a guest where no property can be set. It is off unless that
flag is given, and inert in a service process that started without a
valid mode file and without the property. Its two output files carry
`-sim` in their names. Whoever can write that file or set that property
drives sessions on it: the `adb` shell, and for the property also system
apps and any process on an image with permissive SELinux, as the lab
image is. Never stage it for a user. See [SIM.md](SIM.md) for the two
sources, the operator's commands, the host check and what is untested.

## Device test

Build the calibrated reader using `IMU_MONADO_SERVICE=1` with
openxr/prism14/motion.sh and pin its hash via `--imu-reader-sha256`.
Verify the locally signed service before granting the package access.
Use the temporary activity profile with `--imu-reader` and
`--imu-calibrate`. The optional Android sensor bridge is separate. Install the APK from the staged mount with guest.sh before
launching a regular OpenXR client. The script requests package visibility
at install time and grants the overlay app op only in this guest. A client
binds the service on demand. The compositor defaults to native eye size.
For legacy Vulkan clients the guest drops the unconditional requirement
for VK_KHR_image_format_list and clears the corresponding capability.
XR_KHR_vulkan_enable2 continues to negotiate it at device creation.
Verify process separation, the active Vulkan driver, orientation delivery
and binocular content independently. Look for PacificHMD, MonadoImpl,
monado-ipc-client and the compositor layer in SurfaceFlinger. The worker
reports fresh packets and strictly advancing gyro timestamps separately.
Neither count measures rendered frames. A stationary headset can legitimately
return the same quaternion from many successive IMU samples.

This is a lab installation. The lightweight Java service omits Gradle UI,
notification and background-service management. The exported Binder and
overlay permission require production access-control and lifecycle review.
The component tests in the parent directory cannot establish successful
OpenXR presentation or conformance.
