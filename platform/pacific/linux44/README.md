# Pacific on Linux 4.4.302

This is an experimental source port for the Oculus Go. Keep it off boot
partitions. The combined kernel payload lacks a ramdisk. It cannot replace
a working Android image. On a Go EVT, the [active RAM lab](LAB.md)
verified calibrated framebuffer scanout at 60/72 Hz on both DSI links,
Adreno command retirement and readback, three motion sensor streams
and [12 seconds of encrypted DualSense input](HID-RAM.md) with the
controller on external power. The wearer confirmed light and rumble.
The wearer saw both charts upright and aligned. Full Android on 4.4,
sensor fusion, long-duration gamepad input, optical timing and charge
control remain unverified.

The series includes the [Pacific retire-fence fix](PRESENT.md). A fresh
tree now separates presentation from buffer release. The Android 14
composer also needs the [720-pixel pipe limit](COMPOSER.md) in its
temporary display profile.

## Reproduce the source tree

Use a case-sensitive filesystem, Python 3.9+, tar, patch, GNU make, a host C
compiler, bc, OpenSSL development files and LLVM including lld. Use absolute
paths without spaces. The Python entry point verifies both tarballs before
extracting them into temporary directories, checks individual imported
files, applies the patches without fuzz and refuses to replace a target.
It needs no ADB connection. Use a new source and output directory each time
the patch series or `generate-config.py` changes.

```sh
curl -fL https://codeload.github.com/facebookincubator/oculus-linux-kernel/tar.gz/9475755c1a328a7b873721897ef339a8ad35c86a -o go.tgz
curl -fL https://codeload.github.com/LineageOS/android_kernel_google_marlin/tar.gz/81dd0ed4bd78799e5313771e7abd9f13293fcf83 -o marlin.tgz
export SRC="$PWD/kernel" OUT="$PWD/out"
python3 prepare.py go.tgz marlin.tgz "$SRC"
python3 -B test-present.py "$SRC"
# Put the Android LLVM toolchain's bin directory first on PATH.
sh make.sh pacific_defconfig
sh make.sh dtbs
python3 check.py "$OUT" --dtbs-only
sh make.sh Image.gz-dtb modules
python3 check.py "$OUT"
```

For an Intel macOS host, use a case-sensitive APFS volume. Set
`HOST_INCLUDE` to a directory containing musl v1.2.5's standalone
[elf.h](https://git.musl-libc.org/cgit/musl/tree/include/elf.h?h=v1.2.5)
and `LIBCRYPTO` to a locally built host OpenSSL tree with
`include/openssl/` and `libcrypto.a`. The local build used the host tools
from OpenSSL 1.1.1w for Kbuild only, and NDK Clang 21 for ARM64. Protect
the generated module signing key in the build output. Do not redistribute
that key, personal boot images, or device logs.

## Board assumptions

* Derive `pacific_defconfig` from LineageOS 21's `m1s1_defconfig` and its
  legacy Android backports. Retain signed modules, binder, hwbinder,
  vndbinder, BPF, 4 KiB pages, UFS and ICE. Drop the Pixel panel, sensor hub,
  touchscreen, fingerprint reader and HTC battery policy.
* Build the donor's `hid-sony` in with `CONFIG_HID_SONY=y`. The baseline
  leaves it off. Leave `CONFIG_SONY_FF` off. See the
  [DualShock 4 driver](#dualshock-4-driver).
* Import the two Pacific board descriptions, panels and exact battery profiles.
  Use 4.4 common SoC definitions. Keep the two VDD restriction limits, the
  declared 2 MiB reusable pool at ION ID 30 and the Go's original ramoops layout.
  The donor previously skipped the memory-region parser after allocating
  platform data. Preserve RAM on restart and disable panic-to-download.
* A running EVT Go had an APQ8096pro, UFS at 624000, a BOE dual DSI panel,
  two SPI BMI055 endpoints and LIS2MDL on I²C. The only dynamically loaded
  module observed was WLAN. Use the 4.4 QCA source driver and validate
  firmware and board data separately. Never load the old 3.18 module.
* The Android 7.1 init scripts on that Go program the legacy USB gadget.
  This donor uses configfs. A full system needs USB init adaptation and
  device-specific validation of the HALs, charging, audio, radio,
  thermal limits, suspend, pstore and both display variants.
  See the [platform notes](../README.md) for the userland work.

## Low persistence display

The Pacific MDSS changes retain the stock framebuffer duty controls,
BOE and JDI pulse calculation, split-controller ownership and power GPIO
sequencing. Only the Pacific target with the Oculus duty properties uses
the new calculation. One JDI edge case would encode 1,024 rows as zero
on stock. This version clamps the width to 255 four-row steps. Do not
select the experimental 90 Hz definition. The test target is 60/72 Hz.

```sh
sh test-pacific-panel.sh "$SRC"
sh test-pacific-io.sh "$SRC"
sh test-pacific-rgb.sh "$SRC"
```

These host tests exercise real C functions with stub GPIO and DSI calls.
Verify both rails and backlight pulses on hardware before enabling the panel.
The Pacific path also handles the 3.18 per-channel RGB selector in
the existing buffer word. Test real compositing and scanout separately.

## Power and peripherals

See [sensor and USB tests](PERIPHERALS.md). The Go is a micro-USB device.
Remove the Pixel FUSB302 driver and its HTC charger requirements. The
DWC3 driver uses the PMIC extcon path. The charger and fuel gauge return
before initialization unless the root DT explicitly opts into staged
charging. Neither board opts in. This leaves bootloader and autonomous
PMIC behavior in place. It also prevents normal USB detection. Never
rely on this configuration for charge control or long-running use.

The source includes a provisional staged policy. The stock code indexed
the first voltage threshold for all ages. The port uses the corresponding
age threshold and rejects missing or invalid samples. The persistent
cycle history, input current, temperature cutoffs, shutdown, unplug and
suspend behavior all need hardware validation before enabling the policy.
The host fixture evaluates the table and invalid samples only.

```sh
cc -std=c11 -Wall -Wextra -Werror -Wno-sign-compare \
  -I"$SRC/drivers/power/supply/qcom" test-charge.c -o "$OUT/test-charge"
"$OUT/test-charge"
# Keep any live FDT private. It can contain identifiers and boot arguments.
python3 -B check-board.py "$PRIVATE_EVT_DTB" "$OUT/arch/arm64/boot/dts/qcom/oculus-pacific-v1.1.dtb"
```

The board comparison normalizes phandle references and selects hardware
properties. It excludes boot arguments. The CDP donor adds 20 ms of VDDIO
settling on power-up, which needs verification. The display rails use the
Pacific 800 mA LAB and 300 kΩ IBB settings.

**Memory caveat.** Both trees declare a 2 MiB pool for heap 30. On the
running 3.18 EVT unit the four CMA areas contained 1,024, 5,120, 39,936
and 8,192 pages. None matched a 512-page private area. The 4 MiB alignment
check and default-area fallback in the source could explain this. Retain
the declared layout until allocation tracing confirms the actual backing.

## DualShock 4 driver

`hid-sony` is this tree's driver for the DualShock 4 (054c:05c4, 054c:09cc
and the 054c:0ba0 dongle). `generate-config.py` builds it in. It is real
controller support that can ship, with no lab or simulator part in it.

Read in the prepared source: the HID core withholds those ids from
`hid-generic` whether or not the driver is built
(`drivers/hid/hid-core.c:2128-2132` and `:2759-2766`). Without the option
a DualShock 4 has no driver, unless the kernel is booted with
`hid.ignore_special_drivers=1`, which puts every HID device in the group
that `hid-generic` binds. With the option the driver sets bit 0x8000 of
the device version (`drivers/hid/hid-sony.c:2753-2754`), and Android 14
carries key layouts for that version
([Version_8000](https://android.googlesource.com/platform/frameworks/base/+/android-14.0.0_r1/data/keyboards/Vendor_054c_Product_05c4_Version_8000.kl)).

`CONFIG_SONY_FF` stays off. It selects `INPUT_FF_MEMLESS`, which this
configuration lacks, so the driver registers no force feedback and a
DualShock 4 has no rumble. Turning it on needs the driver's effect
teardown checked on this tree first, with a disconnect while a motor
runs; the [FF teardown candidates](../SONY.md#ff-teardown-candidates)
cover uinput only.

`check.py` requires `HID_SONY`, `UHID` and `IKCONFIG_PROC` in `.config`
beside `INPUT_UINPUT` and `HIDRAW`, and rejects `SONY_FF`. It also decodes
the configuration embedded in `Image` and requires it to equal `.config`,
so an image built before a configuration change is refused. An output
directory built before this driver was turned on fails with `HID_SONY`;
prepare a new source tree and build again.

`UHID` and `IKCONFIG_PROC` come from the baseline. `IKCONFIG_PROC`
provides `/proc/config.gz`, which Android 14's key-layout loader reads in
one of two ways. Both were read, neither was run. At android-14.0.0_r1,
r25, r29 and r37 every layout load asks libvintf for the kernel
configuration
([KeyLayoutMap.cpp](https://android.googlesource.com/platform/frameworks/native/+/android-14.0.0_r29/libs/input/KeyLayoutMap.cpp#99));
libvintf logs a failed read and goes on
([RuntimeInfo-target.cpp](https://android.googlesource.com/platform/system/libvintf/+/android-14.0.0_r29/RuntimeInfo-target.cpp#188)),
and a layout with a `requires_kernel_config` line is then not used. At
android-14.0.0_r50 and r74 only a layout with such a line makes the loader
read the file
([KeyLayoutMap.cpp](https://android.googlesource.com/platform/frameworks/native/+/android-14.0.0_r50/libs/input/KeyLayoutMap.cpp#98)),
and the process aborts when the read fails. Android's DualShock 4 layouts
have no such line. Its DualSense layout requires `CONFIG_HID_PLAYSTATION`,
a driver this tree lacks. The LineageOS 21 source had the first form at
its r25 and r29 merges and took r50 on 2024-06-15, so the
[guest of 2024-03-17](LINEAGE.md) most likely has the first form; the
guest image itself was not read.

Run on a build host with clang 23.1.8, 2026-12-29: the resolved
configuration differs from the previous one in two lines,
`CONFIG_HID_SONY=y` and `# CONFIG_SONY_FF is not set`; `Image.gz-dtb` and
the WLAN module build and `check.py` passes. It fails on the same output
once `.config` there is edited to `HID_SONY` unset or to `SONY_FF` set,
and on an image of the previous configuration beside the new `.config`.
`Image` is 26,726,432 bytes with and without the driver, and its memory
span is the same. Three pairs of builds from fresh trees in three
directories gave `Image.gz-dtb` 9,287, 7,130 and 8,348 bytes larger with
the driver, at 10,900,660, 10,899,439 and 10,900,961 bytes. The byte
counts differ between builds of the same sources; the image carries its
build time and source paths. Not run: a boot of this kernel; this driver
against a pad, real or simulated, on a headset.

## Boot and graphics checks

See the [one-shot RAM diagnostic](PROBE.md) for the offline v0 packager,
tests, restart behavior and limitations. The driver build and the
diagnostic use different DTBs. The latter cannot be used as Android
boot images. Review [display and restart checks](DISPLAY.md) before
attempting panel integration. The donor still produces a QDSP6 Kconfig
dependency warning. Do not assume functional audio from this build.
