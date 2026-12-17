# Pacific on Linux 4.4.302

This is an experimental source port for the Oculus Go. Keep it off boot
partitions. The combined kernel payload lacks a ramdisk. It cannot replace
a working Android image. A successful build says nothing about tracking,
display latency, power management, Android compatibility, or boot success.

## Reproduce the source tree

Use a case-sensitive filesystem, Python 3.9+, tar, patch, GNU make, a host C
compiler, bc, OpenSSL development files and LLVM including lld. Use absolute
paths without spaces. The Python entry point verifies both tarballs before
extracting them into temporary directories, checks individual imported
files, applies the patches without fuzz and refuses to replace a target.
It needs no ADB connection. Use a new source and output directory each time
the patch series changes.

```sh
curl -fL https://codeload.github.com/facebookincubator/oculus-linux-kernel/tar.gz/9475755c1a328a7b873721897ef339a8ad35c86a -o go.tgz
curl -fL https://codeload.github.com/LineageOS/android_kernel_google_marlin/tar.gz/81dd0ed4bd78799e5313771e7abd9f13293fcf83 -o marlin.tgz
export SRC="$PWD/kernel" OUT="$PWD/out"
python3 prepare.py go.tgz marlin.tgz "$SRC"
# Put the Android LLVM toolchain's bin directory first on PATH.
sh make.sh pacific_defconfig
sh make.sh dtbs
python3 check.py "$OUT" --dtbs-only
sh make.sh Image.gz-dtb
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
* Import the two Pacific board descriptions, panels and exact battery profiles.
  Use 4.4 common SoC definitions. Keep the two VDD restriction limits, the
  2 MiB reusable pool at ION ID 30 and the Go's original ramoops layout.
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
```

These host tests exercise real C functions with stub GPIO and DSI calls.
Verify both rails and backlight pulses on hardware before enabling the panel.
The optional per-channel color selection in Oculus's 3.18 MDP layer
buffer is still missing from the donor compositor path.
