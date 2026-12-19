# Reconnecting Sony input bridge

`padmouse --service` watches for the supported [Sony controllers](GAMEPAD.md)
over Bluetooth or USB. It runs as root and exposes system-wide controls.
It needs the existing Go kernel's hidraw and uinput interfaces. Pairing,
Bluetooth link reliability and USB host mode are prerequisites.

## Run once

Build from the repository root with the same Android toolchain as the
[other input tests](README.md). The host tests use a native C compiler.

```sh
HOST_CC=cc input/build.sh --test
input/build.sh
adb push input/build/padmouse /data/local/tmp/padmouse
adb shell chmod 755 /data/local/tmp/padmouse
adb shell 'su -c "/data/local/tmp/padmouse --service"'
```

Stop with SIGTERM or Ctrl+C in the foreground. Disconnecting closes that
pad's virtual devices and releases its physical event grab. A later
reconnection starts a new worker. Avoid starting the standalone gamepad
mode or another app that writes to the same controller at the same time.

* The service accepts Sony 054c:05c4, 054c:09cc and 054c:0ce6 only.
  A compact 10-byte Bluetooth report 01 provides buttons, sticks, D-pad
  and triggers. It exposes no orientation axes. A valid full USB report or
  CRC-checked full Bluetooth report enables the existing rotation pointer.
  Switching modes replaces the virtual device, so Android device IDs can change.
* On a compact connection the service requests calibration once, followed
  by a full-report request if compact reports continue. Use `--no-init` for
  read-only operation with another Bluetooth initializer. Android's HID
  control path can have only one outstanding report transaction.
* After an observed PS release, a new PS edge invokes
  `/system/bin/am start -n org.gorevival.launcher/.LauncherActivity`.
  Install [Go Launcher](../govr/launcher/) before using this feature. The
  virtual pad reserves PS and suppresses its wake press. No command accepts
  data from the controller. The service never registers EV_FF.
* By default, the service tries to suppress duplicate stock input only
  after Android reports a unique matching virtual gamepad and joystick.
  It will only grab an idle physical gamepad with the same HID sysfs
  parent, bus and Sony product IDs. A grab is temporary. On ambiguity or
  denial the original device remains active and duplicate events are possible.
  `--no-grab` leaves stock input alone.
* `--mouse org.gorevival.inputcheck` adds relative touch motion, click
  and two-finger scrolling for that specific foreground package. A comma-separated list
  selects more than one known full-screen 2D app. For example, use
  `--mouse org.gorevival.inputcheck,com.android.gallery3d`. Start a
  fresh gesture after the mouse appears. The same focus restrictions as
  standalone mouse mode apply. The first gesture can be lost during
  registration, and focus checks sample WindowManager rather than
  atomically routing input. Keep this off for ordinary gamepad use.

## Latency and pointer diagnostics

The service feeds every valid full report to the orientation filter. It
publishes the latest changed analog axes every 6 ms, or immediately on
any button or D-pad change. Touch motion and window checks run in a
separate process. If its queue fills, the service removes that mouse
until the controller reconnects so a dropped release cannot leave a click
held. The gamepad continues to work.

After two seconds, another ten seconds and then once a minute, the log
summarizes valid HID reports and virtual gamepad frames. Try turning the
controller during one interval. `pose=absent` means the pad is sending
compact reports. For `pose=full`, `gyro_peak_dps` estimates the highest
angular speed on a single axis and `quat_span` gives the largest change
in any published quaternion component. A high gyro peak with near-zero
span suggests that rotation is failing to reach the virtual axes. The
summary cannot confirm that a particular app consumes those axes.

## Optional Magisk boot service

Only use this after a successful foreground test. Install on a development
headset with Magisk already configured. This copies a private executable
and configuration under `/data/adb/go-padmouse` and one late-start script
at `/data/adb/service.d/91-go-padmouse.sh`. It starts immediately, then
after Android boot completion on each reboot. No system or boot image
changes are needed. Do not leave an earlier foreground worker running.

```sh
adb push input/padmouse-boot.sh /data/local/tmp/padmouse-boot.sh
adb shell 'su -c "sh /data/local/tmp/padmouse-boot.sh install"'
adb shell 'su -c "sh /data/adb/service.d/91-go-padmouse.sh status"'
adb shell 'su -c "cat /data/adb/go-padmouse/log"'
```

Supply any of the service options after `install`. The script accepts
`stop` and `start` for this boot. To stop and remove the installed files
run

```sh
adb shell 'su -c "sh /data/adb/service.d/91-go-padmouse.sh uninstall"'
```

## Launcher dispatch check

This is a **synthetic** uinput test. It cannot establish physical pairing,
gyro accuracy or rumble. Face forward and keep still while the launcher
selects the highlighted app. Each synthetic step first checks launcher
focus, then sends D-pad Left or Right. The last press is Cross. After six
seconds the test checks that Prism or Cinema has focus and logs the package.
It then uses the same PS edge handler to return to Go Launcher and checks
its focus again. A mismatch against the requested target produces a
nonzero exit code. Unrelated window focus stops the test before PS.

The offset is relative to the current highlight. Use −3 through +3, with
zero selecting the current tile. The target argument only verifies the
result. It does not start the app directly. The default sends one Right
and verifies any catalog app. Use a fresh launcher process each time.
With all four apps installed and Cinema highlighted, run

```sh
adb shell am start -S -W -n org.gorevival.launcher/.LauncherActivity
adb shell 'su -c "/data/local/tmp/padmouse --exercise-launcher -1 dawn"'
```

| Expected app | Tile index | Arguments from index 0 |
| --- | ---: | --- |
| Go Cinema | 0 | `0 cinema` |
| Prism Pixel | 1 | `1 pixel` |
| Prism GLES | 2 | `2 gles` |
| Prism Dawn | 3 | `-1 dawn` |

Use `--exercise-stick` in place of `--exercise-launcher` for the left stick.
Selection depends on headset gaze and the installed catalog. Check
`Selected package` and `Launcher focused after synthetic PS` in the output.

## DS4 report gaps on Pacific

One DS4 (054c:05c4) switched to a long Bluetooth sniff subrate after
about 30 seconds. The Go's existing Bluetooth interop table recognizes
a per-address-prefix setting under `INTEROP_UPDATE_HID_SSR_MAX_LAT`.
For this pad the `00:1F:E2` rule with value `0x0001` changed the
observed subrating event from 768/48 slots to 48/48. The underlying
sniff interval stayed at 48 slots, or 30 ms.

Two approximately 60-second windows of inbound HID reports in Bluetooth
HCI traces gave the following results. These are report arrival gaps.
They exclude input processing, app rendering, scanout and optical latency.

| Setting | Reports/s | P95 gap | P99 gap | Max gap |
| --- | ---: | ---: | ---: | ---: |
| Original | 12.98 | 493.9 ms | 522.8 ms | 525.0 ms |
| DS4 override | 34.52 | 56.7 ms | 60.1 ms | 61.7 ms |

This is a prefix rule for one tested family. Check your own controller
address first. It affects other HID devices sharing that prefix and may
increase battery use. It does not fix DualSense disconnects. The optional
Magisk overlay copies the current interop file locally, so remove it
before changing firmware and regenerate it for the new build.

```sh
adb push input/ds4-polling.sh /data/local/tmp/
adb shell 'su -c "sh /data/local/tmp/ds4-polling.sh install"'
```

Use `status` or `uninstall` in place of `install` to inspect or undo it.
The module applies and uninstalls at reboot. The measured session used
a temporary bind mount with the same rule. Cold boot needs a separate
check. No Bluetooth binary change is necessary for this test.
