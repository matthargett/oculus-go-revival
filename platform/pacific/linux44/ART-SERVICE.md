# ART and framework readiness on a temporary Android 14 guest

The [health test](HEALTH-LAB.md) can register Activity Manager and
Package Manager while the framework still waits for the ART daemon.
Even a launch of built-in Settings hit an uninitialized permission
policy. Binder registration alone is insufficient.

Use the same temporary health profile. The ART daemon comes from
the pinned arm64 APEX. The supervisor starts it under its own UID,
1082, with the four verified exports from derive_classpath. Clearing
its environment caused a fatal boot-image lookup on the first request.
The identity has write access to a new cache inside this guest. The
experiment does not grant filesystem-wide override capabilities.

The initial ART run returned 49 failed and 23 skipped optimization
results. The daemon lacked access to create temporary files in the
arm64 cache. Another failure occurred during first-boot trim.
SystemServer advanced the clock from the early kernel time to the
build timestamp, then Android requested post-OTA storage maintenance.
StorageManagerService dereferenced a missing IVold in needsCheckpoint.
The recovery profile has no volume manager, phone fstab or physical disks.

The RAM profile initializes the last-fstrim file on **new tmpfs only**
at the later of the current time or the pinned build time. It checks
both filesystem type and build time, refuses an existing marker and
leaves all persistent filesystems inaccessible. This skips an irrelevant
disk maintenance request. It never issues a trim or supplies a volume
manager. Do not carry this setting into a persistent product.

## Check from the framework shell

Use the shell-UID script described in [the framework lab](FRAMEWORK-LOOP.md).
Verify the real service list and activity state, then query the installed
packages before and after each installation request.

```sh
/system/bin/service list
/system/bin/dumpsys activity processes | /system/bin/toybox grep -E 'mProcessesReady|mBooting'
/system/bin/cmd package list packages -f --user 0 org.gorevival
/system/bin/wm size
```

Use only signed local test builds. Keep APKs, ADB keys, raw logs, images
and crash reports private. Do not copy APKs into /data/app to simulate
an install. The boot scanner collected the certificates and rejected
all three packages because they had no prior package records.

## Hardware observations

The corrected environment stopped the boot-image abort and the temporary
filesystem change avoided the trim crash. The next trial showed 106
services and a physical 1440×2560 display. ART still reported 49 failed
and 23 skipped results. By then the arm64 cache was root-owned at mode
0711. Setting an initial group on the new directory did not persist.
The daemon needs a Pacific service policy before normal app deployment.

A shell-UID PackageInstaller session using an unknown stream length
wrote the 13,321,700-byte Vulkan APK. Package Manager returned the
installed package at version 1 with its own application UID.
PackageManager then dereferenced an uninitialized permission controller
during post-install. The GLES session had been committed, but could not
be confirmed. Dawn could not be installed after the system server died.
The guest had reported mProcessesReady=false and mSystemReady=false.
Wait for both flags before trying to use the packages. Checking for
a published activity service alone is insufficient.

The same boot series repeated the offscreen renderer verification.
All three frames were byte-identical to the earlier results. Those
command-mode tests remain independent of the managed Android lifecycle.

## After boot

The lazy ART daemon exits after the framework releases its last Binder
reference. Recovery init cannot satisfy a later call for `aidl/artd` in
the guest namespace. The package installation can then wait indefinitely
for ART and prevent user data preparation. On the Go, the watchdog saw
the foreground thread blocked in UserDataPreparer.prepareUserData.

In the activity profile only, the existing ART identity supervises the
fixed executable. After a clean exit it starts a fresh instance, allowing
150 ms for services to settle. A signal, startup error or nonzero exit
stops the loop. At most 20 instances can run, sequentially, during the
temporary boot. Wait for phase 1000 and check the user's running state
before launching an app.
