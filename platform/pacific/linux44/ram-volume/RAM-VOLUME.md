# Private Android 14 RAM volume experiment

The lab registers a small android.os.IVold Binder service under the standard vold service name. The Android framework is the pinned ARM64 LineageOS 21 guest. The implementation supports the single pre-created, unencrypted RAM user and no other volumes. It has no physical storage, boot-control or device mapper dependency. The donor vold would import five intentionally absent boot-control libraries and perform block discovery. Neither it nor those libraries is in this addition.

## Scope

* The service requires UID and GID 1000, zero supplementary groups, no new privileges, an empty or unencrypted ro.crypto.state and /data on tmpfs. The existing system, user, misc and profile directories for user 0 must be real directories owned by system on the same filesystem. The helper has no externally supplied filenames.
* The service handles listener registration, health checks, storage capacity from statfs, user-0 lifecycle and directory validation, unlocked state of the unencrypted user, and bounded in-memory package and sandbox tables. It reports no checkpoint, rollback or incremental file support. Trim and idle maintenance report unsupported to their completion callbacks. Unimplemented operations, including block, key, boot and mount requests, return EOPNOTSUPP. There are no simulated disks, FUSE volumes or media events.
* Direct IVold requests are limited to UID 1000 and root. No shell arguments, files or environment variables select the service. The service starts from the fixed diagnostic ramdisk before Zygote. It never loads the donor vold. The storage metrics daemon storaged is separate.
* This does not implement production storage. It cannot fix tmpfs extended attribute limitations, replace encryption or provide an external storage volume. Keep it confined to temporary RAM boots with no physical disk devices exposed.

## Build and inspect

Use the guest framework.sqfs, framework.json, Android SDK dexdump and Android NDK 30.0.16248370 toolchain. Set TOOL to the NDK toolchain bin directory, FRAMEWORK to the staging directory containing both framework files and TMPDIR to a private scratch directory. The two copied system artifacts are local inputs and must remain private.

```sh
umask 077
unsquashfs -processors 2 -cat "$FRAMEWORK/framework.sqfs" system/framework/framework.jar > framework.jar
unsquashfs -processors 2 -cat "$FRAMEWORK/framework.sqfs" system/lib64/libbinder_ndk.so > libbinder_ndk.so
python3 -B generate.py > generated.h
cmp generated.h transactions.h
bash build.sh
python3 -B verify.py "$FRAMEWORK/framework.json"
python3 -B simulate.py
```

Use the [offline framework profile](../OFFLINE-SERVICES.md) with
`--framework services --ram-vold /absolute/path/to/ram-vold`. The builder
checks the service digest. Omit the option for a control run.

The guest service list reported android.os.IVold. The log then recorded
listener registration and unlocked-user queries from system_server. The
earlier guest repeatedly waited for vold. Monitor the Android user and
application launch separately. Registration alone cannot establish that
the framework has completed user startup.

The host simulation replaces transport and filesystem stat results in
memory. The device test covers Binder traffic through the observed
requests. Other callbacks and lifecycle transitions need live testing.

## Credential initialization on unencrypted RAM

After phase 600 LockSettingsService asks vold to associate the first
synthetic password with credential-encrypted storage. The initial lab
service returned EOPNOTSUPP for transaction 44 and system_server exited.
The lab now follows the unencrypted branch in
[LineageOS 21 FsCrypt.cpp](https://github.com/LineageOS/android_system_vold/blob/lineage-21.0/FsCrypt.cpp#L716-L718).
The operation has no work on this single-user tmpfs. The service checks
user zero, the property, filesystem and directory layout. It does not
read or log the trailing secret. Other users and encrypted or non-tmpfs
storage are rejected. This never implements encryption for persistent data.

## Checkpoint completion

After credential initialization, Android calls commitChanges near the end
of startup, even when supportsCheckpoint returned false. Rejecting it
caused a power-manager reboot with reason `Checkpoint commit failed`.
Follow [Lineage's inactive checkpoint case](https://github.com/LineageOS/android_system_vold/blob/lineage-21.0/Checkpoint.cpp#L152-L156).
The service cannot start a checkpoint. It confirms no work is pending
only while the original RAM volume and directories are present. Restore,
checkpoint creation and slot operations remain unsupported. Boot control
is never invoked.

## Internal volume names

When Android prepares internal storage the UUID is a null string. In
the Go's Android 14 libbinder_ndk, the string allocator receives length
-1 and the output pointer itself is null. Writing through it crashed the
initial service in receive_text. The host parcel test now passes the same
arguments and checks both representations. For non-null UUIDs the
allocator still requires an output slot and enforces the original limit.
