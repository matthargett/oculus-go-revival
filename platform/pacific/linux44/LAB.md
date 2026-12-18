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
