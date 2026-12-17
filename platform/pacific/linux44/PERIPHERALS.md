# Pacific sensors on 4.4

Use the pinned Oculus 3.18 and LineageOS Marlin 4.4 source trees. The
sensor importer verifies the original files before copying them and
refuses to overwrite a different version. Apply the sensor patch after
the import.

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
"$NDKBIN/aarch64-linux-android25-clang" -std=c11 -O2 -Wall -Wextra -Werror \
  -I"$TREE/include/uapi/linux/oculus" sensor-probe.c -o sensor-probe
```

Omit `--out` for source-only checks. The host test exercises the patched
USB functions with simulated device state. It cannot verify cable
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

## ARM64 object comparison

Clang 21 with the same 4.4 headers and Kbuild flags on both variants
produced 44-byte primary IRQ handlers for SPI and I²C in each build.
The SPI threaded handler grew from 544 to 552 bytes, I²C stayed at
268 bytes. Total text across SPI, I²C and FIFO shrank from 10,960 to
10,880 bytes. These sizes compare the original and adapted sources
under one toolchain. They cannot establish runtime cache behavior.
