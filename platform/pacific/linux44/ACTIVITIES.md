# Android 14 app startup in the isolated guest

Use the services profile from the same integration series. Apply the
Pacific tmpfs attribute patch when building the diagnostic kernel. Stage and
check the Lineage framework with `--services --metadata`. Use the regular
Zygote, health, composer and RAM volume options. Add `--activities` and
`--software-audio`. For Codec2 and MediaPlayer add `--software-media` from
the media change and push the combined sound32.sqfs first.

## Why the RAM profile differs

* The guest does not expose phone partitions. Omit the donor's persistent
  block-device pathname from its private property set. The Go partition
  table and any content on it are never part of the guest.
* The donor forces wireless display on. Disable that override for the
  offline build. Wi-Fi Direct is absent from the staged feature list.
* Activity Manager needs the signed ModuleMetadata APK. Check its volume
  digest before any service runs.
* Reproduce the private app-data and profile mounts from the signed
  Lineage init.rc. This preserves Android's normal Zygote mount isolation.
  The empty storage views under /mnt contain no user media.
* Package Manager checks the serial number attribute on every user
  directory. On the original tmpfs, getxattr returns ENOTSUP and the
  framework removes the user directories before PermissionController can
  start. The app profile opts its private /data mount into the six small
  Android directory attributes.

### App zygote and WebView process groups

An ordinary application can launch while the first isolated Chromium
renderer crashes system_server. The regular zygote creates process groups
as root. For app zygote and WebView children, [Android 14 instead asks
system_server to do it][process]. In a temporary Go guest, the recovery
hierarchy was writable but its root was owned by root:root with mode
0755. Creating `/sys/fs/cgroup/uid_90000` failed with EACCES. The
ActivityManager process-start handler raised an assertion and the system
service manager died.

Only in the activities profile, check the cgroup2 filesystem and set the
root to Android system:system 0775 before zygote starts, matching the
[LineageOS 21 hierarchy][policy]. [libprocessgroup][library] uses this
owner and mode for new UID and PID groups. Give system:system write access
to the root `cgroup.procs` as well. The [4.4 migration check][kernel]
requires write access at the common ancestor. This bind shares the
temporary recovery hierarchy. The ownership changes last until the RAM
boot ends. Keep the services-only profile's read-only bind.

Run `python3 -B test_activity_cgroups.py` with a host C compiler. It
exercises both branches with fake syscalls, including a wrong filesystem,
unexpected ownership and a failure at each operation. In the guest check
the directory before launching an isolated renderer. Verify the renderer
starts, the same system_server survives and the page returns a report.
Do not disable renderer isolation to make the browser start.

[process]: https://github.com/aosp-mirror/platform_frameworks_base/blob/android-14.0.0_r25/services/core/java/com/android/server/am/ProcessList.java#L2428-L2449
[policy]: https://github.com/LineageOS/android_system_core/blob/lineage-21.0/libprocessgroup/profiles/cgroups.json#L33-L43
[library]: https://github.com/LineageOS/android_system_core/blob/lineage-21.0/libprocessgroup/processgroup.cpp#L646-L688
[kernel]: https://github.com/LineageOS/android_kernel_google_marlin/blob/lineage-21/kernel/cgroup.c#L2851-L2894

## Check a run

The hard deadline can be set up to 300 seconds for this profile. Android
may take over 100 seconds to initialize ART and install services. The
authenticated recovery shell can request an earlier return by creating
`/data/local/tmp/end-pacific-run`. The marker never extends the deadline.

After phase 600, use the shell-UID guest launcher to run `cmd package
install -r --user 0` on a staged APK. Check for an actual process start
and resumed Activity. The package list and the two Activity Manager
readiness flags alone were insufficient on a failed boot. The recovery
ADB transport is separate from the guest Binder service manager.

The guest mounts cgroup2 separately beneath its read-only sysfs view.
Zygote needs to create per-UID process groups. On an earlier run the error
text mentioned CONFIG_CGROUP_CPUACCT, but the preceding libprocessgroup
message reported EROFS on the UID directory. Check the mount before
changing the kernel configuration.

## Optional BMI055 reader

The Zygote profile leaves motion disabled by default. Build the
[Pacific reader](../../../openxr/prism14/MOTION.md#build-and-host-tests)
in a private copy with NDK 30.0.16248370 and the patched kernel headers.
Run the offline check from this directory. Set `OUT` to the kernel build
directory and `PRISM` to the private copy of `openxr/prism14`.

```sh
READER="$PRISM/build/pacific-imu"
python3 -B test-lineage-imu.py "$OUT" "$READER"
```

Append **one** option set to the existing `lineage_lab.py` command with
`--zygote` and its prerequisites. Start with the rate check on a fresh RAM
boot. Leave the standalone sensor probe off.

| Additional options | Guest behavior |
| --- | --- |
| None | Omit the executable and isolate the sensors. |
| `--imu-reader "$READER"` | Check chip IDs, log three one-second sample counts under `PacificIMU`, restore the registers and exit. No pose socket. |
| `--imu-reader "$READER" --imu-calibrate` | Start a single long-lived reader for [stationary calibration](../../../openxr/prism14/MOTION.md#stationary-calibration). Use the `USE_IMU=1` runtime with the same three clients. |

The builder checks the reader's size and SHA-256 before packaging it.
For a trusted local reader build, also supply
`--imu-reader-sha256 "$EXPECTED_SHA256"` using the digest recorded during
that build. The override pins that exact executable for this invocation.
The builder still checks the ARM64 ELF header and size limit. Never
derive the expected digest from an untrusted download.

Both modes retain only the BMI055 gyro and accelerometer on Pacific v1.1.
The v1.0 device tree stays unchanged. If either device is absent or fails
its sysfs identity check, the guest skips the reader. Both device nodes
use mode 0600. The reader runs as UID/GID 1000 without supplementary
groups. Apps receive no raw device access.

Watch for `XR_IMU reader stopped result=0` after observation. A successful
rate check does not establish headset axis mapping or live app tracking.
In calibration mode, wait for a fresh calibrated pose before interpreting
head motion. SIGTERM allows register restoration before the RAM guest
stops. An abrupt restart can interrupt cleanup.

## Starting app windows

A shell EGL probe used the same UID that owned KGSL and ION. Settings
running as an Android Activity instead logged EACCES opening both nodes,
then aborted in RenderThread with EGL_NOT_INITIALIZED. In the app profile
the three shared graphics nodes (KGSL, ION and ashmem) have mode 0666.
The framebuffer remains restricted. Use this only in the temporary
guest with known inputs. Do not deploy it on a daily-use Android build.

Set the inherited nice resource limit for Zygote in this profile. The
earlier zero limit sent SystemUI into a restart loop when its window
management thread set its priority. No application gets a real-time policy.
Keep SystemUI verification enabled, with no ahead-of-time speed build on
each disposable boot. The previous SystemUI compile alone took 32.5
seconds on one trial.

## App launches and internal storage

Use the normal Zygote external storage path even when the lab has no
emulated volume. After user unlock, StorageManager builds an unmounted
fallback using EXTERNAL_STORAGE. If the variable is missing, File(null)
throws in system_server. On the Go this crashed both MediaProvider and
NativeActivity.getObbDir() before any OpenXR call. Inspect the actual
process and exception log. The shell's activity start command returned
Status: ok even when the Activity crashed immediately afterwards.

The path does not create media files or expose a storage volume. Use
bundled assets or each application's private directory for this test.
