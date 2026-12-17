# Pacific sensors and USB on 4.4

Use the pinned Oculus 3.18 and LineageOS Marlin 4.4 source trees. The
sensor importer verifies the original files before copying them and
refuses to overwrite a different version. Apply the sensor patch after
the import. The DWC3 patch is independent of that import. Pair it with
the Pacific charger changes in the same build so PMIC votes return
their actual status.

## What changed

The original SPI and I²C drivers now compile inside the 4.4 kernel. The
packed UAPI headers and primary IRQ handlers are unchanged. The IRQ
timestamp comes from the monotonic clock before the threaded sensor bus
transaction. The Pacific device tree requests the real-time SPI worker
using `qcom,rt-priority`, which Marlin's `spi_qsd.c` already understands.

The IRQ stays masked until userspace supplies its interrupt configuration.
Regulator errors propagate to deferred probe. Suspend and resume commands
own copies of their payloads and reuse the device I/O lock. A resume
fence enters the queue before sample delivery resumes. The SPI write
path clears its address byte and all data bytes before the next read.

The FIFO uses one-byte record lengths. A packed 20-byte SPI header plus
a 255-byte payload needs 277 bytes including the two length fields.
Linux's record-mode `kfifo_avail()` reports at most 255, even with an
empty 4096-byte buffer. The producer now checks free bytes for the whole
pair. Short reads preserve alignment for the next event. Run the actual
sensor service as ARM64. Header comparison across architectures does
not provide a 32-bit compat ioctl implementation.

## Checks

From this directory, with `GO`, `TREE`, `OUT` and `NDKBIN` pointing at the
3.18 sources, patched 4.4 sources, Kbuild output and NDK tool directory,
run the following.

```sh
python3 test-peripherals.py "$GO" "$TREE" --out "$OUT"
python3 sensor-codegen.py "$GO" "$TREE" "$OUT" "$NDKBIN"
"$NDKBIN/aarch64-linux-android25-clang" -std=c11 -O2 -Wall -Wextra -Werror \
  -I"$TREE/include/uapi/linux/oculus" sensor-probe.c -o sensor-probe
```

Omit `--out` for source-only checks. The host test exercises the patched
FIFO functions for all 255 nonzero record lengths, overflow and short
reads, and the USB functions with simulated device state. It cannot verify cable
detection, PMIC registers, host enumeration or actual charging current.

Once the stock VR tracking service is running, launch `sensor-probe`
on the headset with one device path. Options are `/dev/lsm6dsl`,
`/dev/bmi055-accel`, `/dev/bmi055-gyro` and `/dev/lis2mdl`. Presence and
activity depend on the board and tracking service. Exit 77 means the
driver reports its IRQ disabled. This probe never sets sensor registers
or interrupt configuration. Each reader has a private FIFO. Repeating
the same scene with one additional reader on each kernel controls for
its overhead. The ten-second report covers IRQ spacing and elapsed time
from hard IRQ to userspace read, including kernel and userspace
scheduling. It does not measure input-to-photon latency or cache misses.

## Static comparison

The code generation check builds both source revisions with a common
ARM64 configuration and prepared 4.4 headers. The unmodified side is
the published 3.18 driver source. It is independent of the factory
binary. NDK Clang 21.0.0 with size optimization produced these sizes in
bytes before linking.

| Code | Original | Port |
| --- | ---: | ---: |
| SPI driver .text | 4780 | 4728 |
| I²C driver .text | 4284 | 4208 |
| FIFO .text | 1896 | 1944 |
| **Combined .text** | **10960** | **10880** |
| SPI hard IRQ | 44 | 44 |
| I²C hard IRQ | 44 | 44 |
| SPI threaded IRQ | 544 | 552 |
| I²C threaded IRQ | 268 | 268 |
| SPI register read | 236 | 236 |
| I²C register read | 248 | 248 |
| FIFO pair producer | 384 | 384 |
| FIFO read | 532 | 584 |

For each sensor the primary IRQ and register-read helpers had matching
instruction words across the two builds. Both primary IRQ handlers call
`ktime_get` once and return `IRQ_WAKE_THREAD`. The compiler produced no
indirect calls or jumps in the listed functions. The FIFO pair producer
no longer calls `__kfifo_max_r`. The read function has additional
`finish_wait` and `__kfifo_skip_r` call sites. Static call sites do
not indicate how often a path runs. Cache behavior and scheduling
latency require measurements on the headset.

## USB bring-up

The 4.4 DWC3 path takes VBUS and ID events from the PMI8994 extcon and
ignores the Pixel's Type-C role policy. Data-port votes use microamps
with a 500 mA ceiling. The PMIC handles dedicated chargers and charging
downstream ports. The stock one-second fallback for a quiet data port
is opt-in via `dwc3_msm.pacific_legacy_sdp=1`. Keep it off for bring-up.
The PMIC starts at 100 mA on a standard data port. A quiet port may
still be a host waiting to enumerate. The fallback runs on a workqueue
and cancels on a bus connection, current request or detach.

Stock Android 7.1 uses `sys.usb.configfs=0` and writes gadget descriptors,
functions and enable state under `/sys/class/android_usb/android0`.
Marlin's `CONFIG_USB_CONFIGFS_UEVENT` supplies a state attribute, without
these legacy controls. The stock ramdisk therefore still needs a
configfs setup. Preserve the existing USB identifiers, create the gadget,
link `ffs.adb` and any requested media functions, mount FunctionFS before
starting adbd, wait for descriptors and bind the discovered UDC last.
The 3.18 headset reported `6a00000.dwc3`. Discover the name under
`/sys/class/udc` on 4.4. Validate disconnect, reconnect, suspend,
resume and charge-only behavior before relying on USB for recovery.
