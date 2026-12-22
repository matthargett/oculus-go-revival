# Pacific RAM diagnostic

Use only on an unlocked engineering headset with a physical recovery
path. **Never flash this image.** A hang can require a forced power cycle.
The program is a one-shot static ARM64 init. It cannot run Android apps,
pair controllers or offer ADB. After the test the kernel requests a
warm reboot directly into the existing system. The separate
[active lab](LAB.md) adds calibrated scanout, motion sensors, GPU and
Bluetooth checks.

## Offline checks

Complete the kernel build first. Keep its signing key private. The packager
reads the original boot header for geometry and OS version. It discards
the old kernel, command line, identifiers, ramdisk and signature. The
optional emulator test uses Python and Unicorn 2.1.4.

```sh
python3 -B sign-wlan.py "$OUT" "$OUT/wlan.ko"
sh test-pacific-boot.sh "$SRC"
sh test-pacific-handoff.sh "$SRC"
sh test-pacific-board.sh "$GO" "$OUT"
sh test-pacific-charge.sh "$SRC"
python3 -B probe.py "$OUT" "$NDKBIN/aarch64-linux-android25-clang" \
  "$ORIGINAL_BOOT_BACKUP" "$OUT/isolated.img"
python3 -B test-probe.py "$OUT" "$OUT/isolated.img"
# Optional second stage for display bring-up only
python3 -B probe.py "$OUT" "$NDKBIN/aarch64-linux-android25-clang" \
  "$ORIGINAL_BOOT_BACKUP" "$OUT/display.img" --framebuffer
python3 -B test-probe.py "$OUT" "$OUT/display.img" --framebuffer
```

`GO` is the extracted 3.18 source tree. The separately signed WLAN module
is excluded from both ramdisks. The v0 boot images themselves are unsigned.
Hash boot_a and boot_b before and after each temporary boot. Run
`fastboot boot` with one verified diagnostic on the intended device. A
successful transfer alone cannot establish kernel or userspace execution.

## Hardware isolation and evidence

Both DTBs disable UFS, SD, PCIe, USB, charger, fuel gauge, motion sensors,
GPU, firmware loaders and the donor Tasha sound card. The donor
machine driver tried to claim missing HTC amplifier GPIOs eight times
per test. The sound card remains in the normal board build. The packager checks that only the selected
status properties changed. Both PMIC power-on controllers, SPMI, PS_HOLD,
IMEM and ramoops remain. The PMIC may still charge autonomously. The
reset changes its restart reason. Normal Android activity after the
restart is outside the diagnostic.

The default also disables the panel. The optional framebuffer test retains
MDSS, the display links and rails. The kernel initializes the devices.
PID 1 mounts sysfs read-only and reads five fb0 attributes, without opening
the framebuffer, writing pixels or setting brightness. The test can show
that both DSI links probed. It cannot establish that pixels were displayed,
the panel was scanning at 72 Hz or either eye was optically correct.

Collect `/sys/fs/pstore/console-ramoops` immediately on the next Android
boot. Keep the full log private. It can contain serial numbers. Look for
`pacific-probe: PID1 4.4.302-pacific aarch64 OK`, framebuffer registration
and an orderly restart. A missing record is inconclusive. Returning through
fastboot first lost the console in the initial trial.

## Results on one EVT

| Stage | Observation |
| --- | --- |
| Isolated, direct return | PID 1 at 2.410 s and clean restart at 12.413 s in the extended ten-second trial |
| First display probe | DSI0 failed with -EINVAL. A partial 720×2560 registration was followed by an error-pointer dereference during splash handoff. Panic recovery returned to Android. |
| Corrected display probe | Four CPUs online. The split display reported 720 + 720 pixels, fb0 registered 1440×2560 at 1.225 s, PID 1 ran at 1.784 s and restart began at 3.787 s. |

The EVT tree referenced PM8994 MPP5 for panel enable despite disabling
the pin. The port drops that reference, preserves the DC/DC gate on
GPIO11 and handles a failed controller setup before cleanup. The selected
DT comparisons cover 97 nodes and 1,033 matching properties, with an
explicit check of the intentional omission. CNC retains its own wiring.

The final fb0 reported mdssfb_80000, 1440×5120 virtual size, 32 bits per
pixel and duty 10. The BOE 72 Hz definition advertised the 60–72 range.
The dynamic_fps read was unavailable. Audio pinctrl and a flash LED probe
still logged failures. Both 64 MiB boot partitions had identical SHA-256
digests before and after all four attempts. Android 7.1.1 returned on slot B.

## Memory constraints

Stock uses 4 KiB pages. The header addresses differ from observed ARM64
placement. On the EVT, /proc/iomem placed the kernel at 0x80080000 and
the live FDT placed the initial ramdisk at 0x82200000. The packager
reserves 2 MiB immediately below that ramdisk for possible DT placement.
LK's actual placement remains unmeasured. Including BSS in the size
check caught an overlap in the first build with WLAN built in.

The Go bootloader may append skip_initramfs and rootwait. The diagnostic
requires CONFIG_INITRAMFS_IGNORE_SKIP_FLAG. Early faults or a broken
ramdisk can still prevent restart.
