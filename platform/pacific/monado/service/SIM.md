# Scripted head position, controllers and hands for profile training

The Go has a 3DoF head, no hand tracking and one controller this runtime
does not support yet. The browser's profile-guided build is to be trained
on engine pages in 3DoF and 6DoF, with and without hands, with and without
controllers. The browser's own OpenXR input code runs only when the runtime
presents those devices. This variant makes the runtime present them from a
script.

**Never ship or stage this build for a user. Whoever can set one `debug.`
property drives the head position and the input of every session on it.**
The driver does not check who set it. Who can:

- Under Android's enforcing policy: the `adb` shell and apps that run as
  the system user. Other apps cannot (read: AOSP 14 `system/sepolicy`,
  `private/property_contexts` puts `debug.` in `debug_prop`;
  `private/shell.te` and `private/system_app.te` have
  `set_prop(..., debug_prop)`; `private/app_neverallows.te` and
  `private/priv_app.te` forbid untrusted and privileged apps every
  property). Other system domains were not searched.
- On the lab image this build is for: any process on the guest, an
  installed app included. That image boots with
  `androidboot.selinux=permissive` (read: `../../linux44/lineage_lab.py:240`
  and `../../linux44/LINEAGE.md`, step 3). Inferred from permissive mode
  denying nothing; not run.
- Web content cannot set a property in either case.

A property set while the service runs without the scripted devices takes
effect at the next start of the service, so "unset" protects one service
process, not the build.

**Status.** Checked on a Linux host only, against the pinned Monado with
the real `../profile/pacific.hpp` head under the real `prediction.hpp`
(the host check below). Never built with `build.sh`, never run on the
headset, never run under Chromium. What Chromium does with these devices
is read from its source, not measured.

## Build and what marks the build

```sh
PACIFIC_SIM=1 bash build.sh "$OUTPUT"
```

Without `PACIFIC_SIM=1` neither [sim.patch](sim.patch) nor
`pacific_sim.cpp` enters the source copy, and the output is the ordinary
one. With it:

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
  start, whether the property is set or not:
  `PACIFIC_SIM build, not for release: whoever can set debug.pacific.sim scripts the head and input of every session (adb shell and system apps; any process when SELinux is permissive). debug.pacific.sim is set at start, scripted devices present`
  (measured on the host: one such line per start, in process and in the
  service process).

## The property

`debug.pacific.sim` holds a decimal value from 0 to 15. The driver looks
for it when the service starts.

- Unset, empty or anything else at start: the driver is as in an ordinary
  build for the life of that service process. No device is added and no
  call is wrapped (measured on the host: no input source, viewer at the
  tracking origin, position untracked, hand tracker creation refused).
- 0 to 15 at start: two Touch controllers and two hands are added beside
  the IMU head, and the value may be changed while sessions run.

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
| Property unset (ordinary driver) | y = 0.00 m | y = -1.60 m |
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

```sh
adb shell toolbox setprop debug.pacific.sim 0     # before the service starts: 3DoF, no input source
adb shell am force-stop org.freedesktop.monado.openxr_runtime
# start the client; then, while its session runs:
adb shell toolbox setprop debug.pacific.sim 7     # 6DoF, two controllers, hands
adb shell toolbox setprop debug.pacific.sim 10    # 3DoF, the right controller alone
adb shell toolbox setprop debug.pacific.sim 4     # 3DoF, bare hands
adb shell 'toolbox setprop debug.pacific.sim ""'  # and a service restart: scripted devices gone
adb logcat -s PacificSim                          # the start warning, then "mode=N" per change
```

The commands name `toolbox` because on Android 14 `setprop` and `getprop`
are `toolbox` tools, not `toybox` ones (read: AOSP `android-14.0.0_r1`,
`system/core/toolbox/tools.h` lists both and `toolbox/Android.bp` builds
`setprop.cpp`; `external/toybox/Android.bp` has neither). The guest image
carries `toolbox`, `toybox` and a `getprop` link and no `setprop` link
(read: `../../linux44/stage_framework.py:26-31`; [TIMING.md](TIMING.md)
and [IPC.md](IPC.md) say the guest lacks `setprop`). `toolbox setprop`
needs no link: `toolbox` given a tool's name as its first argument runs
that tool (read: `system/core/toolbox/toolbox.c:48-52`). Not run on the
guest: that the staged `toolbox` has the tool and that the guest's
property service takes the write are inferred. Naming `toybox` for it would
fail there with an unknown-command error. If `toolbox setprop` fails too,
this variant needs a mode file read as in `pacific_ipc.h`.

Adding or removing the property needs a service restart, because the
device list and `XrSystemProperties` are fixed at start. A client that
connects on start-up, as a browser does when it looks for a runtime, must
be started after the property is set.

## What a session sees

- The service reads the property at most once per 50 ms, on whichever
  pose, input or role call comes first. There is no thread and no socket.
  The caller can be the compositor's render thread asking for the head
  pose: with the property present that thread makes the read, and writes
  the `mode=N` line when the value changed. It takes no lock for it. The
  cost on the device is inferred to be microseconds, not measured. Without
  the property nothing is wrapped and that thread's path is the ordinary
  one. The read stays on the pose path so that a client that never
  synchronises actions still gets the head switch.
- Head and device positions are functions of the time asked for. A
  controller or hand also turns with the yaw of the newest head call by
  any thread, so its pose depends a little on who asked for the head last.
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
sets the property for each input state and grants the permission:

```sh
node train.mjs --plan matrix --device command --device-settle-ms 500 --dump --pull out/profraw \
  --device-command 'adb -s {serial} shell toolbox setprop debug.pacific.sim $(( {dof}/6 + 2*({controllers}>0) + 4*{hands} + 8*({controllers}==1) ))'
```

## Host check

```sh
MONADO=/path/to/monado EIGEN3_DIR="$OUTPUT/eigen" bash sim-host/run.sh "$OUTPUT/sim-check"
```

Linux with CMake, Ninja, a C++17 compiler, Python 3, glslangValidator,
libudev headers and the Vulkan loader headers Monado's host build asks
for. `CMAKE_EXTRA` passes further CMake definitions. The script extracts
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
  interaction. It reads a mode file in place of the property.
- Not in the committed check: Chromium's seven other profiles (Windows
  Mixed Reality, Odyssey, Index, Vive, HP, Cosmos, Microsoft hand
  interaction), its unused trackpad and shoulder actions, and its hand
  joint checks beyond "located and distinct". A reviewer's scratch client
  with all of Chromium's table had the eleven suggestions this runtime's
  extensions allow accepted, and the same results for the values it
  walked (measured once on 29 December 2026, not kept in the tree).

It checks an unset and a malformed property (driver unchanged, viewer
where the ordinary build has it), then all 16 values and 21 further
changes between them in one session, in process and again with a separate
service process over the IPC, as on the headset: every suggestion
accepted, profile per hand, trigger present, squeeze and thumbstick on a
controller and grasp on a bare hand, menu never pressed, joints active and
distinct, grip pose and its tracked bit, eye height, viewer in `LOCAL`,
head tracked bit, the profile-changed event, select pulsing to full scale
with its boolean press following, and the 6DoF head moving. It fails on a
compiler warning in the changed files, unless each start wrote the
warning once, and unless the head gave predicted poses.

Measured on 29 December 2026 (x86-64 Linux, GCC 13.3): exit 0, with
`off: profile=none select=0 view y=0.00 local y=-1.60 flags=7`,
`suggest /interaction_profiles/oculus/touch_controller: 31 bindings, result 0`
(and result 0 for the other four), `HostHead calls=1006 predicted=1006 check=1`,
and last lines `PASSED mode=on failures=0`,
`start notice lines in service.log: 1`, `service saw 39 mode lines`,
`sim-host: all checks passed`. `sim.patch` applies after every other
patch `build.sh` can apply.

For arm64, measured with NDK r28c (clang 19), which is not the NDK
`build.sh` asks for: `pacific_sim.cpp` compiles without a diagnostic, and
a reviewer linked `openxr_monado` and `monado-service` once from the
source tree `build.sh` prepares, with a stand-in toolchain file, app-glue
header and lens table. `libmonado-service.so` then defines
`pacific_sim_create` and `pacific_sim_attach` and imports
`__system_property_get`; the client library has no `pacific_sim` symbol.

It does not replace a run on the headset. Not tested anywhere:
`build.sh` end to end with its own NDK and the packaging tools,
`toolbox setprop` and `__system_property_get` on the guest, the service
under Android's binder lifecycle, and everything in the browser.

## Re-check on a new Monado pin

`sim.patch` has three hooks: the driver's source list, the Android
prober's device count, and `target_builder_legacy.c`, where the role
lookup of the system devices is replaced after the builder has made
them. The last relies on the static system-devices helper leaving
`get_roles` alone afterwards. Run the host check on any pin change.
