# Scripted head position, controllers and hands for profile training

The Go has a 3DoF head, no hand tracking and one controller this runtime
does not support yet. The browser's profile-guided build is to be trained
on engine pages in 3DoF and 6DoF, with and without hands, with and without
controllers. The browser's own OpenXR input code runs only when the runtime
presents those devices. This variant makes the runtime present them from a
script.

**Never ship or stage this build for a user. Whoever can write one file
under `/data/local/tmp/apptest/` or set one `debug.` property drives the
head position and the input of every session on it.** The driver does not
check who wrote either. Who can:

- The mode file `/data/local/tmp/apptest/sim-mode`: whoever may write
  it, or create and rename files in its directory. With the ownership and
  modes given [below](#ownership-and-permissions) that is the shell user,
  which is the `adb` shell, and root. Under Android's enforcing policy an
  app can read the file and not write it (read: AOSP `android-14.0.0_r50`
  `system/sepolicy`, `private/file_contexts:595` labels
  `/data/local/tmp(/.*)?` as `shell_data_file`;
  `private/untrusted_app_all.te:55-56` allows untrusted apps
  `r_file_perms` and `r_dir_perms` on that type). On the lab image the
  policy denies nothing, so only the owner and the modes keep an app from
  writing it. Inferred; not run.
- The property, under Android's enforcing policy: the `adb` shell and apps
  that run as the system user. Other apps cannot (read: AOSP 14
  `system/sepolicy`, `private/property_contexts` puts `debug.` in
  `debug_prop`; `private/shell.te` and `private/system_app.te` have
  `set_prop(..., debug_prop)`; `private/app_neverallows.te` and
  `private/priv_app.te` forbid untrusted and privileged apps every
  property). Other system domains were not searched.
- The property, on the lab image this build is for: any process on the
  guest, an installed app included. That image boots with
  `androidboot.selinux=permissive` (read: `../../linux44/lineage_lab.py:240`
  and `../../linux44/LINEAGE.md`, step 3). Inferred from permissive mode
  denying nothing; not run.
- Web content cannot write the file or set a property in either case.

A file written or a property set while the service runs without the
scripted devices takes effect at the next start of the service, so "not
there" protects one service process, not the build.

**Status.** Checked on a Linux host only, against the pinned Monado with
the real `../profile/pacific.hpp` head under the real `prediction.hpp`
(the host check below). Never built with `build.sh`, never run on the
headset or the lab guest, never run under Chromium. None of the commands
for the guest in this file has been run there. What Chromium does with
these devices is read from its source, not measured.

## Build and what marks the build

```sh
PACIFIC_SIM=1 bash build.sh "$OUTPUT"
```

Without `PACIFIC_SIM=1` [sim.patch](sim.patch), `pacific_sim.cpp` and
`pacific_sim_mode.h` do not enter the source copy, and the output is the
ordinary one. With it:

- The two output files are `libpacificxr-sim.so` and
  `monado-service-sim.apk`. An ordinary build in the same directory is not
  overwritten. The staging tool reads the two ordinary names
  (read: `../../linux44/lineage_lab.py:186-187`), so it cannot take this
  build by accident. To stage it, copy the pair on purpose:

  ```sh
  mkdir "$OUTPUT/sim"
  cp "$OUTPUT/libpacificxr-sim.so" "$OUTPUT/sim/libpacificxr.so"
  cp "$OUTPUT/monado-service-sim.apk" "$OUTPUT/sim/monado-service.apk"
  ```

  and pass `--monado-dir "$OUTPUT/sim"` with the two hashes `build.sh`
  printed.
- The APK's version name is `pacific-sim` (`aapt2 link --version-name`;
  the manifest has none). `dumpsys package org.freedesktop.monado.openxr_runtime`
  shows it after the copy has lost its file name. Not run: no build tools here.
- The service writes one warning under the `PacificSim` tag at every
  start, whatever the two sources hold:
  `PACIFIC_SIM build, not for release: whoever can write /data/local/tmp/apptest/sim-mode or set debug.pacific.sim scripts the head and input of every session (the file: its owner, root and whoever can write its directory; the property: adb shell and system apps, any process when SELinux is permissive). At start: file valid, property unset or not 0-15, mode source file, scripted devices present`
  (measured on the host, where the path is the host check's: one such
  line per start, in process and in the service process). The end of the
  line says what each source held: `file valid`, `file not usable (errno 2)`
  for a missing file, `(errno 13)` for one the service may not read,
  `(not 0-15)` for any other content; `property valid` or
  `property unset or not 0-15`; `mode source file`, `property` or `none`;
  `scripted devices present` or `absent until the service restarts`.

## The mode and its two sources

The mode is a decimal value from 0 to 15, written with one or two digits.
It has two sources with one meaning:

- The mode file `/data/local/tmp/apptest/sim-mode`, which holds the value
  and at most one newline after it. This is the source for the lab guest,
  which has no `setprop` (read: [IPC.md](IPC.md):8, [TIMING.md](TIMING.md):4-5).
  The lab steers the service there with small files in this directory
  (read: [IPC.md](IPC.md):8-14 and `pacific_ipc.h:18` for `ipc-mode`,
  [DEADLINE.md](DEADLINE.md):19 and `pacific_deadline.h:41` for
  `warp-deadline-enabled`).
- The property `debug.pacific.sim`.

A source is valid when it holds such a value. Anything else is the same
as a source that is not there: a missing, empty, non-numeric,
out-of-range, longer or unreadable file, a directory or a symbolic link
of that name, an unset or empty property (measured on the host:
`sim-host/mode_check.cpp`).

The driver looks at both when the service starts.

- Neither valid at start: the driver is as in an ordinary build for the
  life of that service process. No device is added and no call is wrapped
  (measured on the host with no file, a file holding `16`, an empty file
  and a property holding `16`: no input source, viewer at the tracking
  origin, position untracked, hand tracker creation refused).
- Either valid at start: two Touch controllers and two hands are added
  beside the IMU head, and the mode may be changed while sessions run.
  When both are valid the file gives the mode (measured on the host: file
  2, property 4, the session sees 2).

While the service runs, the source that gave the mode at start is the
only one read. The other is not read again before the next service start,
whatever either of them holds.

- At most once per 50 ms the driver reads that source. If it is valid,
  its value is the mode.
- If it is not valid at that moment the mode stays as it was. **A source
  that becomes invalid while the service runs keeps the last good
  value.** Removing the file, emptying it, writing something else into it
  or clearing the property turns nothing off, and never shows mode 0 or
  the other source's value. The scripted devices go away only at a
  service start with neither source valid.

What follows from that:

- A service that started on the file does not follow the property, and
  one that started on the property does not follow the file. A `setprop`
  or a write of the file that the service does not follow succeeds and
  changes nothing. The start warning and every `mode=` line name the
  source that is followed. A mode file left from an earlier run takes
  over a run meant for the property, so the property's start block
  removes it first.
- A moment in which the file is empty or missing changes nothing, also
  when the property is valid. `echo 7 > sim-mode` leaves the file empty
  for a moment (measured on the host with the property's stand-in valid
  at 0: file emptied in place for 250 ms in mode 7, every look still
  mode 7, no `mode=` line, then `5` written in place and mode 5 seen;
  and in `mode_check`, a second process that rewrites the file in place
  while the first polls it, no poll outside the two values written). The
  commands below rename a finished file into place all the same, so that
  the reader finds the old value or the new one.
- Whoever writes the file in place must write the value with one
  `write`, as `echo` does. The newline is optional, so the `1` of a `15`
  that arrives one byte at a time is read as mode 1 (a reviewer's
  measurement with a scratch writer, not in the committed check). The
  commands below are not affected.
- A FIFO of that name is read as a file is: without a writer it gives no
  value and does not hold the reader (measured on the host), and a value
  written into it is taken (a reviewer's measurement, not in the
  committed check).

| Add | Change |
| --- | --- |
| 1 | 6DoF. The head follows a path of ±0.15 m in x and z and ±0.05 m in y and reports a tracked position. Without it the position is valid and not tracked. |
| 2 | Controllers. `oculus/touch_controller` devices hold the hand roles. |
| 4 | Hands. Both hand trackers are active. A hand whose role no controller holds is an input source too, as `ext/hand_interaction_ext`. |
| 8 | With 2: only the right controller is there, as on a headset with one controller. The left role goes to the left hand when 4 is set, to nothing otherwise. Without 2 it changes nothing. |

The head is at (0, 1.6, 0) m in every value, 0 included. An ordinary build
leaves it at the tracking origin, which Monado treats as the floor, with
`LOCAL` 1.6 m above it. So value 0 is not the ordinary build's 3DoF: the
viewer is 1.6 m higher in every reference space. Measured on the host:

| | Viewer in `LOCAL_FLOOR` | Viewer in `LOCAL` |
| --- | --- | --- |
| No valid source at start (ordinary driver) | y = 0.00 m | y = -1.60 m |
| Value 0 | y = 1.60 m | y = 0.00 m |

Chromium asks for the viewer in `LOCAL` (read:
`device/vr/openxr/openxr_api_wrapper.cc:1486-1493`), so a page's `local`
space has the viewer at its origin here and 1.6 m under it on an ordinary
build. The second is the ordinary build's behaviour and older than this
variant; whether it is wanted there is a separate question. Inferred to be
the same on the headset, since the head device and the builder are the
same files; not run. Orientation is still the IMU daemon's. No sample
means no pose.

The trainer's states map as: 3DoF 0, 3DoF and its one controller 10, with
hands as well 14, 3DoF hands 4, 6DoF hands 5, 6DoF hands and two
controllers 7, 6DoF two controllers 3, 6DoF 1.

## Operator commands

Not run on the guest. The commands are put together from the sources
cited here. The trainer's test runs the file write on a Linux host with
the host's `chmod` and `mv` in place of toybox's.

The guest's `/system/bin` has `sh`, `toolbox`, `toybox`, `am`, `cmd`,
`logcat` and a `getprop` name, and no `setprop`, `chmod`, `mv`, `rm` or
`mkdir` name (read: `../../linux44/stage_framework.py:25-31`). So the
commands name each tool through the binary that holds it, by its full
path, and otherwise use only what `sh` has built in: `echo`, redirection
and `&&`.

- `chmod`, `mv`, `rm` and `mkdir` are `toybox` tools on Android 14 (read:
  AOSP `android-14.0.0_r50`, `external/toybox/Android.bp:91, 94, 111, 118`
  builds `chmod.c`, `cp.c`, `mkdir.c` and `rm.c` for the device;
  `toys/posix/cp.c:19` is `mv`; `android/device/generated/config.h:77,
  369, 407, 489` sets `CFG_CHMOD`, `CFG_MKDIR`, `CFG_MV` and `CFG_RM`).
- `setprop` and `getprop` are `toolbox` tools, not `toybox` ones (read:
  AOSP `android-14.0.0_r50`, `system/core/toolbox/Android.bp:42, 44`
  builds `getprop.cpp` and `setprop.cpp`; `system/core/toolbox/toolbox.c:48-52`
  at `android-14.0.0_r1` runs the tool named by the first argument;
  `external/toybox/Android.bp` has neither). Naming `toybox` for
  `setprop` would fail with an unknown-command error.
- `am` is a shell script on Android 14, which runs `cmd activity` with
  its arguments and finds `cmd` through `PATH` (read: AOSP
  `android-14.0.0_r50`, `frameworks/base/cmds/am/am.sh`). The restart
  lines name `/system/bin/cmd activity force-stop --user 0` instead. That
  needs no `PATH`, and it is how the lab's scripts stop a package (read:
  `caps/run.sh:12, 15`, `../run.sh:20`).
- Inferred, not run: that the staged `toolbox` and `toybox` are the ones
  those sources build, and that the guest's property service takes the
  write. Whether `/system/bin/toolbox setprop` works there is not known.
  The mode file is for the case that it does not.

### Where the commands run

Read in the lab's sources, not run. The first point is inferred from
them.

- The lab's `adb` shell is the recovery's, outside the guest's tree: the
  recovery image carries `adbd`, and the supervisor enters the guest's
  tree after that (read: `../../linux44/lineage_lab.py:34`,
  `../../linux44/framework-loop.c:319`). The recovery's `/system/bin` has
  `sh`, `toolbox`, `toybox` and the donor's links to those two, and no
  `am`, `cmd` or `logcat` (read: `../../linux44/lineage_lab.py:299-309`;
  `../../linux44/FRAMEWORK-LOOP.md:15-19` calls `chmod` by its bare name
  there). It runs as the shell user (read: `../../linux44/framework-loop.c:134`
  wants a pushed file owned by user 2000).
- Commands inside the guest's tree are run by the supervisor as
  `sh /data/local/tmp/apptest/run`, with `PATH=/system/bin` and no
  terminal (read: `../../linux44/framework-loop.c:355-390`, `guest.sh:5`).
- `/data` is one tmpfs seen from both (read: `../../linux44/framework-loop.c:300`,
  `../../linux44/lineage.rc:18`), and the recovery supplies the property
  area (read: `../../linux44/app/APP-PROCESS.md:33`).

So the lines that write the mode file or set the property need only `sh`,
`/system/bin/toybox` and `/system/bin/toolbox`, and are written to work
from either place. The lines that restart the service or read the log
need the guest's tree. Where the `adb` shell cannot reach it, they belong
in the lab's `run` script, as the lab's own lines of the form
`cmd activity force-stop --user 0 "$pkg"` are (read:
`caps/run.sh:12, 15`, `../run.sh:20`). Which of the two an operator has
in a given lab was not tried.

### Which source to use

One check, from the lab host:

```sh
adb shell /system/bin/toolbox setprop debug.pacific.sim 0
adb shell /system/bin/getprop debug.pacific.sim
```

If the second line prints `0`, use the property commands. If it prints
anything else, an empty line or an error, use the mode file commands.
When it prints `0` the property is set from then on, and a service that
starts finds it valid. A run with the mode file is not disturbed by that:
the file wins at start and the property is not read afterwards.

### With the mode file

The lines are typed in an `adb shell`. The trainer's line
[below](#driving-it-from-the-trainer) is the same write as one host
command.

Start. The file must be in place before the service starts.

```sh
/system/bin/toybox mkdir -p /data/local/tmp/apptest
/system/bin/toybox chmod 755 /data/local/tmp/apptest
echo 0 > /data/local/tmp/apptest/sim-mode.new
/system/bin/toybox chmod 644 /data/local/tmp/apptest/sim-mode.new
/system/bin/toybox mv -f /data/local/tmp/apptest/sim-mode.new /data/local/tmp/apptest/sim-mode
/system/bin/cmd activity force-stop --user 0 org.freedesktop.monado.openxr_runtime
```

Then start the client. Mode 0 is 3DoF with no input source.

Change the mode, while a session runs. Here to 7: 6DoF, two controllers
and hands.

```sh
echo 7 > /data/local/tmp/apptest/sim-mode.new
/system/bin/toybox chmod 644 /data/local/tmp/apptest/sim-mode.new
/system/bin/toybox mv -f /data/local/tmp/apptest/sim-mode.new /data/local/tmp/apptest/sim-mode
```

Stop. Removing the file alone changes nothing in a running service, so
the service is stopped as well. The second line clears a property the
check above may have set. On a guest where no property can be set it
fails, and there it is not needed.

```sh
/system/bin/toybox rm -f /data/local/tmp/apptest/sim-mode /data/local/tmp/apptest/sim-mode.new
/system/bin/toolbox setprop debug.pacific.sim ""
/system/bin/cmd activity force-stop --user 0 org.freedesktop.monado.openxr_runtime
```

Why three lines for one value:

- The value is written to `sim-mode.new` and renamed over `sim-mode`. A
  rename within one directory replaces the name in one step, so the
  service reads the old value or the new one and never an empty or
  half-written file. `toybox mv -f` calls `rename` without asking and
  without looking at the target first (read: `toys/posix/cp.c:437-453` at
  `android-14.0.0_r50`). Inferred for the guest's `/data`, a tmpfs; not
  run.
- `chmod 644` comes before the rename, so the file is never in place with
  a mode the service cannot read. Without it the mode would follow the
  shell's umask, which was not read anywhere.

### With the property

Start. The property must be set before the service starts. The first
line removes a mode file left from another run. A valid mode file wins at
start, and the service would then not follow the property for as long as
it runs.

```sh
/system/bin/toybox rm -f /data/local/tmp/apptest/sim-mode /data/local/tmp/apptest/sim-mode.new
/system/bin/toolbox setprop debug.pacific.sim 0
/system/bin/cmd activity force-stop --user 0 org.freedesktop.monado.openxr_runtime
```

Change the mode, while a session runs:

```sh
/system/bin/toolbox setprop debug.pacific.sim 7
```

Stop. The second line removes a mode file left from another run, which
would switch the next start on again.

```sh
/system/bin/toolbox setprop debug.pacific.sim ""
/system/bin/toybox rm -f /data/local/tmp/apptest/sim-mode /data/local/tmp/apptest/sim-mode.new
/system/bin/cmd activity force-stop --user 0 org.freedesktop.monado.openxr_runtime
```

### What the log shows

```sh
/system/bin/logcat -s PacificSim
```

The start warning comes first, with what each source held. Its
`mode source` names the one source this service process follows: `file`,
`property` or `none`. Read it before a run. If it is not the source the
run's commands write, those commands change nothing. Then comes one line
per change, which names the same source: `mode=7 source=file` or
`mode=7 source=property`. After a stop, the next start must say
`scripted devices absent until the service restarts`.

Choosing the source, changing it, adding the first source or removing the
last needs a service restart, because the source, the device list and
`XrSystemProperties` are fixed at start. A client that connects on
start-up, as a browser does when it looks for a runtime, must be started
after the file is written or the property set.

### Ownership and permissions

The service must be able to reach and read the file, and nobody but the
operator should be able to replace it.

| Path | What it needs | What the lab gives |
| --- | --- | --- |
| `/data`, `/data/local`, `/data/local/tmp` | Search permission (`x`) for the service's user. | `0755 root root`, `0751 root shell`, `0771 shell shell` (read: `../../linux44/lineage.rc:17-20`). Each has `x` for others. |
| `/data/local/tmp/apptest` | Search permission for the service's user. Write permission for the operator only. | Made by the shell user, by `adb push` (read: `../../linux44/FRAMEWORK-LOOP.md:16`, `../../linux44/framework-loop.c:134`) or by the `mkdir` above. Its mode after `adb push` was not read anywhere, so the start block sets `755`: owner `shell`, `x` for others, no `w` for others. |
| `/data/local/tmp/apptest/sim-mode` | Read permission for the service's user. | Owner `shell`, mode `644` from the `chmod` above. |

- The service's user is inferred, not looked up on the guest. The package
  is installed by the shell user with `cmd package install` (read:
  `guest.sh:5, 15`) and its manifest shares no user id (read:
  `AndroidManifest.xml:1-2`), so the package manager gives it an
  application user of its own. That user is neither `shell` nor in the
  `shell` group, so it reaches these paths as "others". That is why the
  table asks for `x` and `r` for others.
- The lab's precedent is `ipc-mode` in the same directory, which the same
  service opens the same way after the operator's `chmod 644` (read:
  [IPC.md](IPC.md):8-12, `pacific_ipc.h:18`).
- The policy does not stand in the way on the lab image, which is
  permissive. Inferred; not run.
- If a permission is wrong the start warning says
  `file not usable (errno 13)`, and the variant stays off unless the
  property is valid.

## What a session sees

- The service reads its mode source at most once per 50 ms, on whichever
  pose, input or role call comes first. There is no thread and no socket.
  The caller can be the compositor's render thread asking for the head
  pose: with the scripted devices present that thread makes the read, and
  writes the `mode=N source=...` line when the value or its source
  changed. It takes no lock for it. With neither source valid at start
  nothing is wrapped and that thread's path is the ordinary one. The read
  stays on the pose path so that a client that never synchronises actions
  still gets the head switch.
- What that read costs the calling thread. For the file it is three
  system calls: `open` with `O_RDONLY|O_CLOEXEC|O_NONBLOCK|O_NOFOLLOW`,
  one `read` of at most 15 bytes and `close`. There is no stdio and no
  allocation (measured: the arm64 object of `pacific_sim.cpp` imports
  `open`, `read`, `close` and `__system_property_get`, and no `fopen`,
  `malloc`, `operator new` or `getenv`). For the property it is one
  `__system_property_get`. A poll reads one source only, the one that
  gave the mode at start, also when that source is not valid.
  - Measured on the host by `sim-host/mode_check.cpp`, 200000 reads
    each, x86-64 Linux, ext4: a valid file takes a median of 1337 ns per
    poll (99th percentile 2339 ns), a missing file 653 ns (1028 ns). Each
    figure includes two clock readings, 29 ns together. Over fifteen runs
    of the check on that host that day, this one included, the medians
    were 940 to 1397 ns and 628 to 895 ns.
  - Not measured on the device. Inferred: a few microseconds, at most 20
    times a second, on a thread with a deadline of milliseconds.
  - These calls can wait. `O_NONBLOCK` keeps a FIFO of that name from
    holding the caller (measured on the host) and does nothing for a
    regular file. On the lab guest `/data` is a tmpfs (read:
    `../../linux44/lineage.rc:18`), so no storage is waited for.
    Inferred, not measured: on a `/data` backed by flash an `open` whose
    directory entry is not cached can wait for storage, and under memory
    pressure so can any of the three.
- Head and device positions are functions of the time asked for. A
  controller or hand also turns with the yaw of the newest head call by
  any thread, so its pose depends a little on who asked for the head last.
  Before the first head call that yaw is 0 (measured on the host: a
  controller located before any head call sat 0.2 m to the side of its
  place).
- A change of roles steps the role generation, so a session rebinds at its
  next `xrSyncActions` and gets `XrEventDataInteractionProfileChanged`
  when the kind of source in a hand changes.
- When a source goes away its interaction profile stays reported and its
  actions go inactive. Chromium makes an input source only while the
  trigger action is active (read: Chromium at the browser's pin,
  `device/vr/openxr/openxr_input_helper.cc:144`).
- Controllers and hands sit about 0.45 m in front of the head and follow
  its yaw and position. Select and squeeze pulse every 4 and 6 seconds,
  the thumbstick circles, and the menu and system buttons are never
  pressed (Chromium ends the session on menu: `openxr_input_helper.cc:129-135`).
- A 3DoF controller reports an estimated position, a 6DoF one a tracked
  one, a hand always a tracked one.
- `XrSystemProperties` report position tracking and hand tracking for the
  life of the service, in every value. Chromium does not read them.
- Switching 1 on or off moves the head by up to about 0.2 m in one step.

Two effects of a switch in Chromium, read at the pin and not run in a
browser. Neither is a fault of the page, and a record that shows one
should not be taken for one:

- A click the script never made. Chromium skips a hand that has no
  trigger before it updates that hand's pressed flag
  (`device/vr/openxr/openxr_input_helper.cc:144-146`, then 164-167). If a
  switch takes a source away while its trigger is pressed, the page gets
  `selectend` from the removal
  (`third_party/blink/renderer/modules/xr/xr_input_source.cc:632-644`),
  the flag stays set, and the first frame in which that hand has a source
  again Chromium reports a click: `selectstart`, `select` and `selectend`
  in one frame, with user activation (`xr_input_source.cc:333-362`,
  `471-472`). Select is pressed for at most 0.6 s of every 4 s, so at most
  about one switch in seven that removes a source does this. It could be
  avoided here by holding a role change until that hand's select is
  released, at the cost of a switch that takes up to 0.6 s longer; not
  done, since a stray `select` does no harm to profile training.
- One frame of the old profile list. After a switch that changes the kind
  of source in a hand, the first `xrSyncActions` already reports the new
  profile (a reviewer's measurement on the host with a scratch client;
  the committed check looks after three), while Chromium renews its
  profile list
  only when it polls the profile-changed event
  (`device/vr/openxr/openxr_api_wrapper.cc:1698-1703`). Inferred: one
  frame can carry the new source with the old profiles before the page
  sees the source replaced.

Read in Chromium at the pin, not measured: a held controller whose hand is
tracked (2 and 4 together) is one `XRInputSource` with the controller's
profiles, its gamepad and an `XRHand` (`openxr_input_helper.cc:180`,
`openxr_controller.cc:599-604`); a bare hand has the hand profiles;
`emulatedPosition` follows the tracked bit (`openxr_api_wrapper.cc:1540`).
The page must ask for `hand-tracking` and the site must hold the
hand-tracking permission (`content/browser/xr/service/xr_permission_results.cc:95-96`).

### The one controller is a Touch, and a Go's will not be

A 3DoF controller state presents one Touch. That trains Chromium's
one-source path and its gamepad code with a thumbstick, squeeze and face
buttons. It is not what a Go controller will produce:

- Chromium binds no `oculus/go_controller` profile. The nearest profile it
  binds is `khr/simple_controller`, with `/input/select/click` alone,
  which it reports to pages as `generic-button` (read:
  `device/vr/openxr/openxr_interaction_profiles.cc:72-73, 294-304`).
- The pinned Monado has both device names, `XRT_DEVICE_GO_CONTROLLER` and
  `XRT_DEVICE_SIMPLE_CONTROLLER` (read: `src/xrt/include/xrt/xrt_defines.h:853,857`),
  and the `oculus/go_controller` profile (`src/xrt/auxiliary/bindings/bindings.json:872`).
  It gives a device the application's bindings for its own profile, or
  for a profile it has a rebinding from. Its rebindings from the simple
  controller name many targets and not the Go controller (read:
  `src/xrt/auxiliary/bindings/rebindings/80-simple_controller.json`;
  `src/xrt/state_trackers/oxr/actions/oxr_suggested_profile_array.c:100-165`).
  Inferred, not run: a device named `XRT_DEVICE_GO_CONTROLLER` gets no
  binding from an unpatched Chromium and is no input source at all.

What each route to the real thing needs:

- Select only, unpatched browser: the Go controller driver presents
  itself as `XRT_DEVICE_SIMPLE_CONTROLLER`, or Monado gains a
  simple-to-Go rebinding entry. To train it, this file needs a further
  value that presents a scripted device of that name with a select
  click, and the trainer a state or a command for it.
- Trackpad as well: a browser patch that adds `oculus/go_controller` to
  Chromium's table (trigger, trackpad click, touch and axes, mapped to
  the `oculus-go` input profile), a driver or scripted device named
  `XRT_DEVICE_GO_CONTROLLER`, and the same further value here.

Neither is in this tree.

## Driving it from the trainer

[The browser's trainer](../../../../browser/pacific/workloads/README.md#the-matrix-plan)
runs one host command for each input state and grants the permission.
There is a command for each source. The check under
[Which source to use](#which-source-to-use) says which one to give. The
start and stop lines around the run are the ones above.

With the property:

```sh
node train.mjs --plan matrix --device command --device-settle-ms 500 --dump --pull out/profraw \
  --device-command 'adb -s {serial} shell /system/bin/toolbox setprop debug.pacific.sim $(( {dof}/6 + 2*({controllers}>0) + 4*{hands} + 8*({controllers}==1) ))'
```

With the mode file:

```sh
node train.mjs --plan matrix --device command --device-settle-ms 500 --dump --pull out/profraw \
  --device-command 'adb -s {serial} shell "echo $(( {dof}/6 + 2*({controllers}>0) + 4*{hands} + 8*({controllers}==1) )) > /data/local/tmp/apptest/sim-mode.new && /system/bin/toybox chmod 644 /data/local/tmp/apptest/sim-mode.new && /system/bin/toybox mv -f /data/local/tmp/apptest/sim-mode.new /data/local/tmp/apptest/sim-mode"'
```

The trainer hands the line to `sh` on the lab host. The host's `sh` works
out `$(( ))`, also inside the double quotes, and `adb` gets the rest as
one argument for the device's shell, which does the redirection and the
`&&`. Measured on the host with an `adb` that prints its arguments
(`node --test` in the trainer's directory): for `6dof+hands+controllers`
the device's shell is given
`echo 7 > /data/local/tmp/apptest/sim-mode.new && /system/bin/toybox chmod 644 /data/local/tmp/apptest/sim-mode.new && /system/bin/toybox mv -f /data/local/tmp/apptest/sim-mode.new /data/local/tmp/apptest/sim-mode`.

## Host check

```sh
MONADO=/path/to/monado EIGEN3_DIR="$OUTPUT/eigen" bash sim-host/run.sh "$OUTPUT/sim-check"
```

Linux with CMake, Ninja, a C++17 compiler, Python 3, glslangValidator,
libudev headers and the Vulkan loader headers Monado's host build asks
for. `CMAKE_EXTRA` passes further CMake definitions. The output
directory's path may be at most 76 bytes long, because the service's
socket is made under it and Monado takes a socket path of at most 107
bytes. The script says so and stops when it is longer. The script extracts
the pinned archive, applies `combined-samplers.patch`, `guest.patch` and
`sim.patch` as `build.sh` does, and `sim-host/host.patch`, which puts the
Pacific head and this file into the host's simulated driver.

- The head is the real `pacific.hpp` device under the real
  `prediction.hpp`, wrapped in the order `pacific.cpp` wraps them, so the
  scripted position sits on a predicted orientation as on the device.
  `sim-host/host_head.cpp` feeds it from a packet thread in place of the
  IMU socket, at a fixed heading. Left out: the socket session and its
  reconnects. The lens table is synthetic: the calibration is not needed.
- `sim-host/sim_check.cpp` is an OpenXR client with the shape of
  Chromium's input code at the pin: one action set per hand, actions
  without subaction paths, a boolean press, a float value and a boolean
  touch action per button, one suggestion call per profile, both sets
  synchronised with a null subaction path, and a hand counted as an input
  source only while its trigger button has an active action (read:
  `device/vr/openxr/openxr_controller.cc:195-252, 273-324, 413-460, 646-715`,
  `openxr_input_helper.cc:144, 195-207`). It makes Chromium's suggestions
  for five of its twelve profiles: the simple controller, Touch, Touch
  Plus and Touch Pro (the runtime lists both extensions) and EXT hand
  interaction. It steers the runtime by writing the mode file or the
  property's stand-in, and for the edge cases both.
- `sim-host/mode_check.cpp` runs `pacific_sim_mode.h`, the reads and the
  choice between the two sources, without Monado. It checks what counts
  as a value, each kind of file that does not, which source wins at
  start, that a poll reads that source alone and holds the value when it
  is not valid, and that a FIFO does not hold the reader. It has a second
  process rewrite the file in place for 300 ms while the property's
  stand-in holds 0, and wants every poll to give one of the two values
  written. It times one poll of the file.
- Not in the committed check: Chromium's seven other profiles (Windows
  Mixed Reality, Odyssey, Index, Vive, HP, Cosmos, Microsoft hand
  interaction), its unused trackpad and shoulder actions, and its hand
  joint checks beyond "located and distinct". A reviewer's scratch client
  with all of Chromium's table had the eleven suggestions this runtime's
  extensions allow accepted, and the same results for the values it
  walked (measured once on 29 December 2026, not kept in the tree).

The host has no `/data/local/tmp/apptest` and no property service, so the
host check names both sources through the environment:

- `PACIFIC_SIM_FILE` is the path of the mode file, in place of
  `/data/local/tmp/apptest/sim-mode`. It is read once, at start. **It is
  for the host check only.** The device build does not read the
  environment: the lines are compiled for the host alone (measured: the
  arm64 object does not import `getenv`, and holds the device path).
- `PACIFIC_SIM_PROPERTY` is the path of a file that stands in for
  `debug.pacific.sim`, in host builds only. A separate service process
  can follow it as it would the property.

The script runs `mode_check` first, then builds, and fails on a compiler
warning in the changed files. Then it runs five sets. The first is in
process only. The other four run in process and again with a separate
service process over the IPC, as on the headset.

1. No file and no property; the same with the property's stand-in not
   named; a file holding `16`; an empty file; a property holding `16`.
   In each the driver is unchanged and the viewer is where the ordinary
   build has it.
2. The file valid at start and no property: all 16 values and 21 further
   changes between them in one session, each written to a new file and
   renamed into place, as the operator's commands do. Every suggestion
   accepted, profile per
   hand, trigger present, squeeze and thumbstick on a controller and
   grasp on a bare hand, menu never pressed, joints active and distinct,
   grip pose and its tracked bit, eye height, viewer in `LOCAL`, head
   tracked bit, the profile-changed event, select pulsing to full scale
   with its boolean press following, and the 6DoF head moving. All 39
   `mode=` lines must say `source=file`.
3. The property valid at start and no file: the same walk through the
   stand-in. All 39 `mode=` lines must say `source=property`.
4. Both valid and different at start, file 2 and property 4. The session
   must see 2, and the property must not be read again. Then, with a
   look about every 10 ms that must never show another mode: the property
   changed to 5 (still 2), a file with 7 renamed into place (7), the
   property set to 0 and the file emptied in place for 250 ms (still 7),
   `5` written in place (5), the file removed for 250 ms with the
   property still at 0 (still 5), the property set to 6 (still 5), the
   file written as 3 (3). The `mode=` lines must be exactly
   `mode=2 source=file`, `mode=7 source=file`, `mode=5 source=file`,
   `mode=3 source=file`.
5. The property valid at start, at 4, and no file. Then the file written
   as 3 (still 4: the file is not read), the property removed for 250 ms
   (still 4), the property set to 5 (5). The `mode=` lines must be
   exactly `mode=4 source=property`, `mode=5 source=property`.

Each start must write the warning once, with what the sources held, and
the head must give predicted poses.

Measured on 29 December 2026 (x86-64 Linux, GCC 13.3), from this
directory, with an output directory whose path is 76 bytes long: exit 0,
with

- `rewrite in place against 127940 polls in 300 ms, property valid at 0: the file read empty 125506 times, the mode changed 1131 times, 0 polls outside 7 and 15`,
- `poll cost over 200000 reads each, file system type 0xef53: clock alone median 29 ns; valid file median 1337 ns, 99th percentile 2339 ns; missing file median 653 ns, 99th percentile 1028 ns`
  and `PASSED mode_check failures=0`,
- `off: profile=none select=0 view y=0.00 local y=-1.60 flags=7` and
  `PASSED mode=off failures=0` in each of the five runs of the first set,
- `suggest /interaction_profiles/oculus/touch_controller: 31 bindings, result 0`
  (and result 0 for the other four) and
  `HostHead calls=1006 predicted=1006 check=1`,
- `on-file.err has 39 mode lines from the file, 39 in all` and
  `on-property.err has 39 mode lines from the property, 39 in all`, and
  the same for `ipc-file.service` and `ipc-property.service`,
- `mode  7 held over 25 looks in 250 ms, 0 elsewhere: the file is empty in the middle of a rewrite in place, the property valid at 0`,
  `mode  5 held over 25 looks in 250 ms, 0 elsewhere: the file is removed, the property valid at 0`,
  `mode  5 held over 15 looks in 150 ms, 0 elsewhere: the property changes after the file is removed`
  and
  `edges.err: mode=2 source=file mode=7 source=file mode=5 source=file mode=3 source=file`,
  and the same mode lines in `ipc-edges.service`, with 23, 24 and 15
  looks,
- `mode  4 held over 20 looks in 200 ms, 0 elsewhere: a file is written after a start on the property`,
  `mode  4 held over 25 looks in 250 ms, 0 elsewhere: the property is cleared, a file valid at 3`
  and `late.err: mode=4 source=property mode=5 source=property`, and the
  same mode lines in `ipc-late.service`,
- one start notice in each of the 13 logs, and the last line
  `sim-host: all checks passed`.

With an output directory whose path is 77 bytes long the script printed
`The output directory's path is 77 bytes long. Use one of at most 76: the service's socket path is 31 longer, and Monado takes at most 107.`
and ended with exit 1 before it built anything (measured the same day).

`sim.patch` applies after every other patch `build.sh` can apply
(measured before the mode file was added; the patch is unchanged).

Each of these changes to a scratch copy made the check fail, in
`mode_check` and in the runs with Monado, in process and over the IPC
(measured the same day, each from the built tree of the run before it):

- The other source read when the followed one is not valid, which is
  what the driver did before this rule: `mode=0 source=file` lines in the
  edge run after the file was emptied and after it was removed, and
  `mode=3` in the late run.
- No value held when the source is not valid.
- The property winning at start.
- The file read at every poll, whatever gave the mode at start.
- The source that did not give the mode at start read at every poll.
- No newline allowed after the value.

Naming the wrong source in the `mode=` line failed the runs with Monado
and not `mode_check`, which does not see that line. The unchanged copy
passed the same way.

For arm64, measured with NDK r28c (clang 19), which is not the NDK
`build.sh` asks for: `pacific_sim.cpp` with `pacific_sim_mode.h` compiles
with `-Wall -Wextra` without a diagnostic. Before the mode file was
added, a reviewer linked `openxr_monado` and `monado-service` once from
the source tree `build.sh` prepares, with a stand-in toolchain file,
app-glue header and lens table. `libmonado-service.so` then defined
`pacific_sim_create` and `pacific_sim_attach` and imported
`__system_property_get`; the client library had no `pacific_sim` symbol.
That link was not repeated with the mode file.

It does not replace a run on the headset. Not tested anywhere:

- `build.sh` end to end with its own NDK and the packaging tools.
- Every command under [Operator commands](#operator-commands) on the
  guest: that the staged `toybox` has `mkdir`, `chmod`, `mv` and `rm`,
  that the staged `toolbox` has `setprop`, that the guest's property
  service takes the write, and that
  `/system/bin/cmd activity force-stop --user 0` stops the service from
  where the operator types it.
- That the service's user can read the mode file with the ownership and
  modes given, and what the start warning says there.
- That a rename on the guest's `/data` is never seen half done by the
  service.
- What one poll costs on the device, for the file and for the property.
- `__system_property_get` on the guest, the service under Android's
  binder lifecycle, and everything in the browser.

## Re-check on a new Monado pin

`sim.patch` has three hooks: the driver's source list, the Android
prober's device count, and `target_builder_legacy.c`, where the role
lookup of the system devices is replaced after the builder has made
them. The last relies on the static system-devices helper leaving
`get_roles` alone afterwards. Run the host check on any pin change.
