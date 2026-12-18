# Keep Android user directories on a RAM-only guest

On the Linux 4.4 lab kernel, tmpfs rejects all `user.*` extended attributes.
Android 14 reads `user.serial` to verify that a directory belongs to the
expected Android user. PackageManager treats `ENOTSUP` as a verification
failure and tries to destroy the directory.

The optional [tmpfs patch](pacific-tmpfs-xattrs.patch) allows six exact
names on an explicitly opted-in tmpfs instance. Android can store
`user.serial`, `user.default`, `user.inode_cache`, `user.inode_code_cache`,
`user.cache_group` and `user.cache_tombstone`. Each value is limited to
64 bytes. VFS permission checks, security hooks and existing tmpfs xattr
storage remain in use. Other mounts keep their original behavior.

## Build and check

Use the [kernel build instructions](README.md) with a fresh source tree
and build directory. From this directory, after `prepare.py` and before
building the kernel, run

```sh
python3 -B test-pacific-tmpfs-xattrs.py "$SRC"
patch -d "$SRC" -p1 -f -F0 < pacific-tmpfs-xattrs.patch
python3 -B test-pacific-tmpfs-xattrs.py "$SRC"
```

The host test checks the pinned source hashes and applies the patch to a
temporary copy if needed. It compiles the new option branch and validator
and checks their behavior with two simulated mounts. It does not mount a
filesystem or run Android.

Use this kernel only in a temporary guest. Append `,android_xattrs=1` to
the option list of its **initial** `/data` tmpfs mount. Remounts cannot
change the setting. Leave other tmpfs instances alone. The default kernel
does not recognize this option.

Check `/proc/mounts` for the option on `/data`, then inspect PackageManager
logs for user-directory verification and creation of app cache directories.
The mount and all its attributes disappear on reboot.

## Pacific result

In the first Android 14 RAM boot with the opt-in mount, the serial-number
failures were gone and Package Manager preserved the user directories.
Zygote passed the app-data mount step for SystemUI and PermissionController.
The next failure was the separate read-only cgroup mount, which must
support creating per-UID process groups.
