# Exercise Android 14 framework code without installing a system

Use the [temporary recovery lab](LINEAGE.md) and stage the
[verified volumes](STAGE-FRAMEWORK.md) and [app checks](app/APP-PROCESS.md).
Apply the watchdog and SquashFS changes before building the kernel.
Add `--framework full --hold 144` to the builder. The full volume has a
fixed byte count and digest. The 32 nested ext4 filesystems mount with
journal replay disabled. The binder service manager runs under system
UID from this image. Only the shell UID executes uploaded tests.

Use only a trusted USB host. Require the temporary transport, kernel and
UID first. Keep the image, APKs, test folder and logs private.

```sh
adb -s PACIFICRAM shell 'uname -r; id -u; cat /proc/mounts'
adb -s PACIFICRAM push -Z "$PRIVATE/apptest" /data/local/tmp/
adb -s PACIFICRAM shell '
  cd /data/local/tmp && chmod 0444 apptest/* &&
  chmod 0555 apptest/check-native && touch launch-1'
adb -s PACIFICRAM push -Z "$PRIVATE/stage/framework.sqfs" /data/local/tmp/
adb -s PACIFICRAM shell 'dmesg | grep pacific-fw'
adb -s PACIFICRAM pull /data/local/tmp/log-1 "$PRIVATE/log-1"
python3 -B app/verify-framework-app.py "$PRIVATE/log-1"
```

Wait for the last log line to report exit and signal zero before pulling.
A small mount-only exercise instead uses `--framework probe` and pushes
probe.sqfs to /data/local/tmp/framework.sqfs. Its single package is the
runtime APEX. Neither mode mounts device partitions. The lab linker
configuration is specific to the signed image and intentionally shares a
single set of libraries between named APEX namespaces. It is unsuitable
for production isolation.

## Go observations

Recovery libbinder expects the RECO tag. Regular framework requests use
SYST. The system service manager also needs the nested selinuxfs mount.
With both fixed, service list showed android.os.IServiceManager. Android
14 read all three original Prism manifests and loaded their ARM64 entry
points. The full parser still needs IPermissionManager.getSplitPermissions
in system_server. The activity launch command reported a missing activity
service. The shell SurfaceFlinger test timed out after seven seconds.
No Activity, Android window or OpenXR session was established by this test.
