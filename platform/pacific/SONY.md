# Sony input on the Go and the 4.4 donor

**A kernel port is optional for the existing hidraw bridge.** A working HID
link and full input reports are prerequisites either way. A kernel driver
cannot fix a Bluetooth link that disconnects before HID enumeration. For
native DualSense gamepad, motion, touch and rumble interfaces, plan a
`hid-playstation` backport or equivalent driver. The userspace bridge can
remain an interim orientation pointer. Neither approach tracks position.

| Kernel | Driver evidence |
| --- | --- |
| [Go 3.18.31](https://github.com/facebookincubator/oculus-linux-kernel/blob/9475755c1a328a7b873721897ef339a8ad35c86a/drivers/hid/hid-sony.c#L2053) | The running config enabled HIDRAW, UHID and generic HID, with HID_SONY and INPUT_FF_MEMLESS disabled. The source has USB and BT support for DS4 05c4. |
| [LineageOS 21 Pixel 4.4.302](https://github.com/LineageOS/android_kernel_google_marlin/blob/81dd0ed4bd78799e5313771e7abd9f13293fcf83/drivers/hid/hid-sony.c#L2882) | hid-sony adds DS4 09cc and dongle 0ba0. The generated configuration builds it in with `HID_SONY=y` and leaves `SONY_FF` and `INPUT_FF_MEMLESS` off ([DualShock 4 driver](linux44/README.md#dualshock-4-driver)). Built, not booted. |
| [Linux v6.6](https://github.com/torvalds/linux/blob/v6.6/drivers/hid/hid-playstation.c) | The shared Sony driver handles DS4 and DualSense, including separate gamepad, sensor and multitouch reports. Neither older tree contains it. |

For a 4.4 prototype, isolate the report and calibration code first. The
donor already has `hid_hw_raw_request`, `hid_hw_output_report`, multitouch
slots and memless FF. Resolve Kconfig, ID ownership and the special-driver
table together so hid-sony and hid-playstation cannot both claim a pad.
Adapt the ID allocator and omit optional multicolor LED support initially.
The 3.18 power-supply interface also predates the descriptor API used by
the newer driver. Bring up one transport at a time. Check USB, then BT,
calibration, CRC, report rate, duplicate events, disconnect while vibrating,
reconnect and suspend. Verify Android `InputDevice` capabilities separately.
The native motion node does not produce the bridge's quaternion axes, and
multitouch events alone do not guarantee a working Android mouse cursor.

## Check reports and key layouts

From this directory set `LINUX` to a trusted Linux v6.6 tree, `INPUT` to the
repository's `input` directory and `TOOL` to the NDK LLVM bin directory.

```sh
python3 test_sony.py "$LINUX/drivers/hid/hid-playstation.c" "$INPUT" \
    --cross "$TOOL/aarch64-linux-android34-clang"
python3 layout.py bridge "$ROM/system/usr/keylayout/Generic.kl"
python3 layout.py playstation "$AOSP/frameworks/base/data/keyboards/Vendor_054c_Product_0ce6.kl"
python3 layout.py generic "$AOSP/frameworks/base/data/keyboards/Vendor_054c_Product_0ce6_fallback.kl"
```

The report test builds a temporary host program with upstream packed
structures and the existing bridge parser. It checks USB/BT report lengths,
Cross, trigger, touch, motion, timestamps, output motor fields and CRC using
synthetic packets, then optionally checks target compilation. It requires
a little-endian host, C compiler and zlib. It performs no HID writes.

The layout checker compares buttons and axes only. Exit code 1 lists
mismatches. Verify the actual device ID, version, scan codes and selected
layout before choosing a profile. The unlocked OTA had only the Sony 0268
layout. Against its Generic.kl, the Sony generic-HID profile has 14 mismatches
(Cross 305 maps to B), hid-playstation has six, and the virtual pad has
zero. The latter intentionally uses a separate identity. Android 14's
[DualSense native layout](https://android.googlesource.com/platform/frameworks/base/+/android-14.0.0_r1/data/keyboards/Vendor_054c_Product_0ce6.kl)
requires HID_PLAYSTATION. Its [fallback](https://android.googlesource.com/platform/frameworks/base/+/android-14.0.0_r1/data/keyboards/Vendor_054c_Product_0ce6_fallback.kl)
uses different trigger and right-stick axes. DS4 also has [versioned layouts](https://android.googlesource.com/platform/frameworks/base/+/android-14.0.0_r1/data/keyboards/).
Use the matching API's layout grammar. Keep Generic.kl unchanged.

## FF teardown candidates

**Keep virtual EV_FF disabled on stock Go.** The existing bridge experiment
observed a panic in `uinput_dev_erase_effect` on removal. The published kernel
contains two relevant paths. A teardown flush can request an erase after
the peer has gone. A failed send can signal a completion before it was
initialized. Source inspection cannot assign a definitive root cause to the
recorded panic.

The GPL-2.0-only patch candidates adapt the upstream
[teardown flush guard](https://github.com/torvalds/linux/commit/e8b95728f724797f958912fd9b765a695595d3a6)
and [request lifetime fix](https://github.com/torvalds/linux/commit/6b4877c7bdc6ae39ce03716df7caeecf204697eb)
by Dmitry Torokhov. Pacific needs the FF flush interface exported. The 4.4
donor already guards teardown. Both candidates initialize completion before
slot publication and make the submitting thread responsible for unlinking.

```sh
python3 test_uinput.py pacific "$GO"
python3 test_uinput.py marlin "$PIXEL"
```

This applies each candidate to temporary source copies and compiles its
actual submit and flush callbacks with host test doubles. It checks normal
close, teardown, interrupted reservation, failed send and the peer's success
and error returns. It does not build a kernel or exercise races. Review
concurrency, request timeouts and motor shutdown, then validate disconnect
stress in an isolated test kernel before considering virtual force feedback.
Native Sony FF uses a separate path.
