# Android 14 init and ADB in Go RAM

A Sailfish OTA supplies prebuilt Android userspace. The kernel, board
description, USB role selection and boot geometry must match Pacific.
Use only the output of this builder for a temporary boot on an already
unlocked Go. Never boot or install a phone image or change slots.

## Private inputs

1. Follow the [kernel](README.md) and [RAM probe](PROBE.md) instructions.
   Check both original boot partition hashes and keep the backups off device.
   Retain a charged headset, its serial and a known working data cable.
2. Obtain an [archived signed build](https://archive.org/download/lineage-archive-20240413/sailfish/21.0/lineage-21.0-20240317-nightly-sailfish-signed.zip)
   and verify the complete OTA with the [LineageOS public key and verifier](https://github.com/LineageOS/update_verifier/tree/9ffcf56a0fe152467da2971f0e6b2b79a42f7890).
   Extract boot, system and vendor locally from the payload. This builder
   pins the extracted boot bytes and uses its recovery files only.
3. Use the public part of your existing ADB key. Keep the result private.
   This is an old development image with permissive SELinux, a known USB
   host and a time limit. Keep it offline.

| Input | Bytes | SHA-256 |
| --- | ---: | --- |
| Sailfish OTA, March 17 2024 | 807065155 | ab0692860d102be809b6faf75e71b056246d1616387a86d967c81926c9c43d53 |
| Extracted boot.img | 29966336 | 2cdadceebd69b1e5048b162c8115ee36e97abb005575893c8051ef49be9ece16 |

## Build and observe

Use an absolute path for the NDK compiler and a fresh private output file.
The builder consumes a backup from the Go for geometry validation. Only
the last command in this block communicates with the bootloader.

```sh
python3 -B lineage_lab.py "$OUT" "$NDKBIN/aarch64-linux-android25-clang" \
  "$ORIGINAL_BOOT_BACKUP" "$DONOR_BOOT" "$HOME/.android/adbkey.pub" "$IMAGE" --hold 100
fastboot -s "$SERIAL" boot "$IMAGE"
```

The separate guard starts before Android init and requests reboot after
the configured 20–180 seconds. Allow extra time for the normal OS to
return. A failed kernel can still need a manual power cycle. Neither an
installer nor a phone fstab is included. Both DTBs disable internal storage.
The RAM filesystem and any uploads disappear at reboot.

```sh
adb -s PACIFICRAM shell 'uname -r; getprop ro.build.version.sdk; id -u'
adb -s PACIFICRAM shell 'getprop ro.adb.secure; getprop init.svc.servicemanager'
adb -s PACIFICRAM shell 'cat /proc/mounts; ls /dev/block'
```

Observed 4.4.302-pacific, API 34, UID 2000, secure ADB, a running recovery
service manager and a successful push/readback. Check that no UFS device
is visible. After each run, verify the old serial, slot, normal Android
boot completion and both original hashes. A working recovery transport
alone says nothing about activity launch, display or audio.
