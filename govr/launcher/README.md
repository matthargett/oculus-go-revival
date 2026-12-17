# Go Launcher

A small ARM64 VrApi library for Oculus Go on Android 7.1. It looks for four
enabled, exported activities on entry and when recentered. Only available
cards are shown. No account, root, internet or storage access is needed.
Bluetooth and Bluetooth Admin allow user-initiated reconnection of saved
gamepads on Android 7.1.

| Card | Android component |
| --- | --- |
| Go Cinema | `org.gorevival.cinema/.CinemaActivity` |
| Prism · Vulkan | `org.gorevival.prism/android.app.NativeActivity` |
| Prism · OpenGL ES | `org.gorevival.prism.gles/android.app.NativeActivity` |
| Prism Dawn | `org.gorevival.prism.dawn/android.app.NativeActivity` |

Use the same SDK, NDK, JDK and VrApi setup as [Go Cinema](../cinema/README.md).
From the repository root, run

```sh
govr/launcher/build.sh
adb install -r govr/build/launcher/launcher.apk
adb shell am start -n org.gorevival.launcher/.LauncherActivity
```

The local debug key lives at `govr/keystore/launcher.keystore`. Keep it for
updates. Do not redistribute Oculus SDK files or commit keys or APKs.

## Controls

* Look at a card or aim a tracked Go remote. Use the trigger or trackpad
  click, A / Cross, Enter, Space or Volume Up to open the highlighted app.
* D-pad, left stick and Volume Down cycle cards. Move your head or pointer
  deliberately to return to aiming. Back or B exits.
* Press Start or hold Volume Down for half a second to recenter and
  rescan. Starting the launcher again also recenters its existing task.
  With the [Sony service](../../input/SERVICE.md) running, PS returns
  from other apps. Without it, a delivered Android Mode key recenters.
* For a paired DS4, try PS once. If the light goes out, hold Volume Up
  in the launcher for one second and release, or press C on a keyboard.
  Hold Share + PS on the DS4 until it flashes rapidly. For DualSense,
  use Create + PS. Keep the launcher open and the pad nearby. It tries
  saved gamepad entries for up to 36 seconds and shows the link status.
  A connected status means the HID profile is up. It does not verify
  button delivery or resolve the DualSense disconnect seen in testing.
  The launcher uses the API 25 BluetoothInputDevice profile, matching
  gamepad class and known controller names. It never scans, accepts a
  pairing prompt, erases keys or toggles the radio.
* With the [Sony bridge](../../input/GAMEPAD.md) in full-report mode,
  aim the aqua ring at a card and press Cross or R2. The first pose
  centers the pointer. Click the touchpad to center again or to switch
  controllers, then hold still for a second. The pad measures orientation
  only. The stick and D-pad take priority until you move the pad about
  four degrees after release or click the touchpad.
* For hands-free testing, add `--ez dwell true` to the start command.
  Looking at a card for about 1.65 seconds opens it. Omit that flag to
  return to click activation.

The HOME alias is disabled by default. An optional
`adb shell pm enable org.gorevival.launcher/.Home` allows Android to list
this app as a HOME candidate without setting a default. To withdraw it use
`adb shell pm disable org.gorevival.launcher/.Home`.

## Checks

From this directory run `c++ -std=c++17 test.cpp -o /tmp/go-launcher-test &&
/tmp/go-launcher-test` for catalog, pointer, stick and mesh checks.
For a device check, launch each available card, return, aim between cards
and use the D-pad. Check that the next launch matches the highlighted title.
The room is one static triangle mesh rendered from each eye's predicted
view into 1024×1024 swap chains. Menu artwork is drawn once at startup.

With the default native input hooks, VrApi may log gamepad keys in
`InputHooks_Internal` without delivering them to the app. The launcher
sets `VRAPI_EAT_NATIVE_GAMEPAD_EVENTS` to zero after initialization.
Verify a virtual or physical gamepad, since an injected keyboard-source
`adb shell input keyevent 96` can mask the problem.

For either app, inspect `adb logcat -s GoVR` for `Pad motion` and `Pad key`.
A profile of 31 means a named Sony bridge with RX, RY, RUDDER and WHEEL.
16 means that bridge has no orientation axes. Values below 16 identify
other devices or an unavailable device. Check that `q` changes when
rotating the controller and `aim=1` appears. Stillness can stop motion
events, so the aim stays visible until another input takes over or
Android reports that the controller disconnected.
