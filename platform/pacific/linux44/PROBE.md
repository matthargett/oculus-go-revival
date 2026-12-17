# RAM diagnostic

This is an unsigned engineering image for a temporary boot on an already
unlocked Pacific. Never flash it. Do not distribute it as an upgrade.
A hung boot may require a physical power cycle. The display is disabled
and a bootloader splash may remain visible. Neither ADB nor an Android
launcher is expected while this diagnostic runs.

## Build offline

Finish the main kernel build first. Keep the module signing key private.
The scripts use only the header of a local original v0 boot backup. They
do not reuse its kernel, ramdisk, signature, command line or identifiers.
The optional emulator test uses Python with Unicorn 2.1.4.

```sh
python3 -B sign-wlan.py "$OUT" "$OUT/wlan.ko"
python3 -B probe.py "$OUT" "$NDKBIN/aarch64-linux-android25-clang" \
    "$ORIGINAL_BOOT_BACKUP" "$OUT/ram-probe-unsigned.img"
python3 -B test-probe.py "$OUT" "$OUT/ram-probe-unsigned.img"
sh test-pacific-boot.sh "$SRC"
sh test-pacific-board.sh "$GO" "$OUT"
sh test-pacific-charge.sh "$SRC"
```

`GO` is an extracted stock source tree. The Wi-Fi module is built
separately to keep the ARM64 image below a conservative physical address
limit. `sign-wlan.py` verifies its CMS signature with the certificate
embedded in this kernel. This module is excluded from the diagnostic.
The boot image itself remains unsigned. Bootloader acceptance is untested.

## What success looks like

The standalone program opens only /dev/kmsg. It verifies PID 1, the exact
release 4.4.302-pacific and aarch64. After two seconds it requests a warm
restart to the bootloader on success, or a normal reboot on mismatch.
Check for the literal marker `pacific-probe: PID1 4.4.302-pacific aarch64 OK`
in console-ramoops after returning to stock. A fastboot response alone
could also mean an image was rejected. An absent marker is inconclusive.
Retain the public test outcome, keep raw console logs private.

The program has no shell, mount, storage, network, charger or USB gadget
logic. The generated DTBs disable UFS, SD, PCIe, USB, charger, fuel gauge,
panel, sensors, GPU and firmware loaders. The packager re-parses both
DTBs and requires only the selected status properties to have changed.
SPMI, both power-on controllers, PS_HOLD, IMEM, memory reservations and
ramoops must remain. The PMIC can retain autonomous behavior and the
reset changes its restart reason. Bootloader and subsequent Android
activity are outside the control of this diagnostic.

## Bootloader constraints

The stock header uses 4 KiB pages. Its address fields do not describe
the observed ARM64 load addresses. On one EVT, /proc/iomem placed the
kernel at 0x80080000 and the live FDT reported the initial ramdisk at
0x82200000. The packager reserves 2 MiB immediately below that ramdisk
for possible DT placement. LK's actual tree placement remains
unmeasured. The kernel's ARM64 image_size
includes BSS. Checking the compressed payload length alone would have
missed the first build crossing this boundary.

The Go bootloader may append skip_initramfs and rootwait. The probe
requires CONFIG_INITRAMFS_IGNORE_SKIP_FLAG. An early hang or an unpack
failure can still prevent the restart. An isolated boot proves neither
the full device tree nor Android userspace.
