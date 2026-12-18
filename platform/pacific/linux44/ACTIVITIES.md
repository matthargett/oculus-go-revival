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
