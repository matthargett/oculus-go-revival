# Pacific hardware checks in RAM

Use only on an unlocked development Go with a working physical recovery
path. These are one-shot experiments. **Never flash a lab image.** The
[original diagnostic](PROBE.md) remains available for read-only checks.
The active display lab opens the framebuffer, draws, changes brightness
and switches refresh rates. A failed kernel can require a power cycle.

Build the kernel as described in [README.md](README.md). From this
directory, with NDK Clang for aarch64-linux-android25, a backup of the
original Go boot image, the prepared kernel tree and its Kbuild outputs:

```sh
python3 -B lab.py "$OUT" "$TREE" "$CC25" "$BACKUP" /tmp/scan.img --hold 10
```

Use the unlocked bootloader's temporary boot command only. The helper
uses a small freestanding PID 1 to mount proc and sysfs and supervise a
static ARM64 program. It does not mount the Android partitions. The
loader expects standard descriptors and an initialized procfs. NDK r30
requires MADV_WIPEONFORK for its random cache, so this static binary
draws uncached random bytes through getrandom and fails on errors.

The logical display is 2560×1440 rotated clockwise into 1440×2560.
The physical split is between columns 719 and 720. Each link transmits
part of **both** eyes. Check for upright L and R targets, a central
cross, a near ring and a continuous grid. Teal with one lower bar is
60 Hz, amber with two is 72 Hz. Each rate uses alternating framebuffer
pages. Four challenges change one eye on one link at a time. The base
frame must then return on both links.

After Android returns, collect the prior console immediately and keep it
private. Run `python3 -B verify-scan.py console-ramoops`. The verifier
requires both display interface MISR signatures to change and restore
correctly, 90 hardware vsync intervals per rate, and no DSI command
timeouts. These checks cannot prove brightness, panel emission, optics,
distortion correction, motion-to-photon latency or agreement with a
wearer's IPD. This is an alignment chart and does not run VrApi.

## Optical alignment

A horizontal 120.96 mm panel with 63.50 mm between the lenses puts the
infinity marks at columns 608.04 and 1951.96. Half-panel centers introduce
about 64 pixels of unintended crossed disparity. The nominal chart draws
at 608 and 1952. The inner ring has another 9 pixels of inward shift per
eye. The left and right letters are intentionally different.

For lens correction add `--mesh "$MESH"`. Use the owner's original
`/persist/calibration/distortion-mesh.bin` on this Go. We also checked
the factory fallback in `/system/etc/calibration/`. Keep both private.
The packager accepts the observed v6 layout and geometry, validates
the finite, monotonic tangent coordinates and their origins, and strips
the header. Each row has 33 left and 33 right RGB tangent pairs. The
worker interpolates each channel at pixel centers on a 40 × 45 pixel
lattice and clips outside the 90° field. It builds one static chart per
refresh rate. The four electrical challenges stay in physical coordinates.
The refresh measurements do not describe continuous rendering speed.

Run these host tests without a device. Omit the last argument for
synthetic, layout and nominal checks alone.

```sh
python3 -B test-optics.py
cc -std=c11 -Wall -Wextra -Werror -O2 test-pacific-optics.c -o /tmp/go-optics
/tmp/go-optics "$MESH"
```

In a 15-second hold per mode on the EVT, the wearer confirmed that
both charts appeared upright and aligned. The 12 DSI signature
pairs matched the combined run. The 90 measured intervals per mode
were 16,679–16,686 µs and 13,901–13,907 µs respectively.
This visual check does not measure optical latency.

## Optional BOE strobe trace

The normal build omits per-command logging. For a separate diagnostic
build apply `patch -d "$TREE" -p1 < trace-pulse.patch` to a prepared
tree before Kbuild. Run the lab with the original brightness and duty
settings. Use `python3 -B verify-scan.py --mesh --trace console-ramoops`
to check each transmission against the vertical total, brightness,
10% duty limit, left-link ownership, timing change and final power-down.
To return to the standard source tree, reverse the patch with
`patch -R -d "$TREE" -p1 < trace-pulse.patch` and rebuild.

The tested BOE EVT used 5019 total rows at 60 Hz and 4183 at 72 Hz.
The four DCS packets transferred 16 bytes for each change. Pulse width
registers 49 and 41 program 196 and 164 rows respectively. These are
command results. Measuring light output requires a separate optical test.

## Why the panel could stay dark

The original 4.4 port could produce correct HWC scan timing while
DSI0 timed out on the backlight command ending at register 0x67.
On the BOE EVT, LK left the command DMA control at 0x94000000 on both
links. Bit 31 requests a synchronized trigger, but the panel only
sends DCS on its left link. Restoring the stock host-mode setup at
LINK_READY changed this to 0x14000000 on both links and eliminated
the timeouts. The fix requires the Pacific duty-cycle properties,
left-only DCS and a video panel. Test with
`sh test-pacific-dsi.sh "$TREE"` on the prepared source.

To exercise the static C library compatibility path on the host, run
`cc -std=c11 -O2 -Wall -Wextra -Werror test-lab-random.c -o /tmp/test-lab-random && /tmp/test-lab-random`.

## GPU

Add `--kgsl "$FIRMWARE" --no-display` to check the GPU in isolation.
Collect the original Go's a530_pm4.fw, a530_pfp.fw, a530v3_gpmu.fw2
and a530v3_seq.fw2 from /system/etc/firmware and a530_zap.mdt plus
a530_zap.b00 through .b02 from /firmware/image. Keep all files in one
private directory. Never publish diagnostic images with vendor files.

This enables only the KGSL 3D node and its own ZAP firmware loader
among the masked accelerator and peripheral loaders. Check the chip
ID and loaded microcode versions, context creation, a 4 KiB allocation,
metadata and CPU mapping. Submit a fixed 24-byte indirect buffer through
`IOCTL_KGSL_GPU_COMMAND`. It contains a NOP and a single write to the
middle of that same allocation. Wait for the context timestamp, verify
its retirement, invalidate CPU caches and check that the command bytes
and guard words are intact and the result is `53005300`. Destroy the
context before releasing the allocation. This exercises the command
processor without running a graphics shader. Use
`sh test-pacific-kgsl.sh "$TREE"` for mock device and error handling tests.

## IMU

Use `--imu --no-display` to sample all three EVT sensors. See
[IMU-RAM.md](IMU-RAM.md) for register values and checks. The worker
reads all three sensors together and restores the volatile settings.

## Bluetooth

Use `--no-display --bt "$ROME" --bt-host "$LOCAL" --fast` for a controller
check. ROME holds the original Go firmware. LOCAL holds the Go's own
six-byte address in HCI order. Keep both and the image private. This
loads volatile settings, validates the radio, powers the Linux H4 adapter
and detaches. It does no inquiry. See [BT-RAM.md](BT-RAM.md) for the
observed transport quirks and host fixtures. Test HCI teardown with
`sh test-pacific-hci.sh "$TREE"`.

For a timed DualSense test see [HID-RAM.md](HID-RAM.md). Only that
separate, address-pinned mode attempts a Bluetooth connection.

For a headless Bionic worker after the KGSL check, see [NATIVE.md](NATIVE.md).
