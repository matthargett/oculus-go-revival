# Start Android 14 Zygote and system_server in RAM

The shell-UID package test cannot create a real Android application
process. This separate startup exercise runs the prebuilt 64-bit Zygote
from the signed image. It does not load user applications into a
privileged process.

Follow [the allocator test](ALLOCATOR.md) and append
`--zygote --suspend-service "$SUSPEND"`. Extract SUSPEND from the verified
system image at /system/bin/hw/android.system.suspend-service. The
builder pins its SHA-256. Use the same verified framework and display
volumes as the only inputs to this test. Omit the shell command file
and launch-1 marker for the basic preload test. All writable Android
directories live in RAM. Neither boot partition is mounted. Keep the
device offline and all console output private. This permissive image
exposes a development shell to the paired host.

```sh
adb -s PACIFICRAM push -Z "$PRIVATE/display/display.sqfs" /data/local/tmp/
adb -s PACIFICRAM push -Z "$PRIVATE/stage/framework.sqfs" /data/local/tmp/
adb -s PACIFICRAM shell 'ps -A | grep -E "zygote|system_server|manager|allocator"'
adb -s PACIFICRAM shell 'getprop sys.system_server.start_count; getprop sys.boot_completed'
adb -s PACIFICRAM pull /data/local/tmp/fw-start "$PRIVATE/zygote-log"
```

## Observations on the Go

1. The command-mode shell could not change Dalvik cache ownership. The
   lab creates a separate RAM cache and starts the system executable with
   its expected identity. It derives the four classpaths locally from the
   signed SDK extension and pins the exact byte count and SHA-256 before
   accepting them.
2. With only chroot, Zygote rejected the inherited core-oj.jar descriptor.
   The kernel exposed the path under /mnt/fw. Moving the mount in a private
   mount namespace produced the expected /apex paths. The descriptor check
   stays intact. The recovery environment retains its own mount tree.
3. Specialization then failed preparing /mnt/user/0. A temporary /mnt/user
   and the 64-bit-only ABI properties let Zygote finish preload, fork and
   start system_server as UID 1000. The observed preload count was 17,299
   classes. The process registered system_server_dumper and reported one
   server start. Binder then waited for apexservice.
4. A registered diagnostic service is insufficient to launch applications.
   Check for activity, package and permissionmgr, managed display services
   and a working runtime before treating this as an Android HOME boot.

The initial boot with the APEX service had 16 Binder services. Adding
the suspend service took that to 24. A status of activated was misleading.
The daemon published it even when all 32 APEX activations failed. Count
the actual successful mounts and check for failures in the private log.

```sh
adb -s PACIFICRAM pull /data/misc/apex-log "$PRIVATE/apex-log"
grep -c 'Successfully mounted package' "$PRIVATE/apex-log"
grep 'Failed to activate' "$PRIVATE/apex-log"
```

A read-only /sys blocked the required read_ahead_kb write. Restrict
writable queue controls to this attribute on RAM-only APEX loop devices.
Once the daemon replaces the initial mounts, the kernel can recycle their
low loop IDs. Hiding those IDs caused the daemon to stall after the
first four activations on this Go. The framework and vendor volume IDs
remain hidden. The installer also needs ANDROID_DATA and a private
/data/misc/installd for its layout version.

With these changes the daemon reported 32 successful package mounts,
activated all 32 and registered apexservice. It also logged 24 busy
unmounts while replacing the initial mounts. This is a bootstrap test.
It does not cover APEX updates or rollback. The service list then showed
25 entries including installd and activity_task. The suspend service
registered but could not access the kernel power controls. SurfaceFlinger
started and waited for HIDL IComposer 2.1. The system server waited for
SurfaceFlingerAIDL. A shell command to start Prism failed with
`Can't find service: activity`. The framework never signalled boot
completion. The application itself had not yet been installed.

For this check, run the following as the shell-UID guest script through
the [framework probe](FRAMEWORK-LOOP.md) once system_server has started.
Keep an independent reboot guard on every attempt.

```sh
/system/bin/service list
/system/bin/toybox timeout -s KILL 3 /system/bin/cmd activity start -W -n org.gorevival.prism/android.app.NativeActivity
```
