# Pacific EVT motion sensors in a RAM boot

A stock headset has a tracking service that programs the sensors. The
diagnostic RAM image has no such service. A passive reader would see
disabled interrupts. [probe-imu.h](probe-imu.h) supplies the volatile
settings, verifies the readback and consumes the events on all three
devices concurrently. Use it only in the diagnostic environment.

## Stock reference

[imu-settings.c](imu-settings.c) opens three existing devices read-only
and queries the interrupt configuration, chip identity and a fixed list of
control registers. During stock Android 7.1.1 tracking on the EVT test
unit it returned these values. Register numbers and values are hexadecimal.

| Device | ID | IRQ read | Rate | Selected controls |
| --- | --- | --- | ---: | --- |
| BMI055 gyro | 0f | 7 bytes at 02 | 1 kHz | 0f=00 10=82 11=00 13=00 15=80 16=01 18=01 21=00 |
| BMI055 accel | fa | 7 bytes at 02 | 1 kHz | 0f=03 10=0e 11=00 13=00 17=10 1a=80 20=05 21=00 |
| LIS2MDL | 40 | 10 bytes at 64 | 100 Hz | 60=8c 61=02 62=11 |

The kernel probes an alternative LSM6DSL on SPI 5.0. A missing alternative
on a BMI055 board is expected. This diagnostic does not implement an
LSM6DSL configuration. The BMI055 gyro and accelerometer use separate
SPI chip selects and interrupt lines. The LIS2MDL uses I²C.

## Power and data alignment

The stock PM8994 LVS2 switch has a fixed 1.8 V input, within the
1.71–3.60 V sensor supply range. The initial Marlin kernel ignored the
Oculus `fixed-voltage` property. The regulator core rejected all three
SPI probes with `-EINVAL` before reading a chip ID. Restoring the fixed
voltage in the RPM switch descriptor lets the regulator core verify
the consumer's voltage range. The switch exposes no voltage-setting
operation and the patch sends no voltage change to the PMIC.

LIS2MDL's ten-byte read begins at 0x64. The first four bytes are
threshold, interrupt source and status. Decode XYZ as three signed
little-endian samples at offsets 4, 6 and 8 (registers 0x68–0x6d).
Treating the first six bytes as XYZ can create a false Y count of
3840 (status 0x0f shifted left by eight).

## Reading a run

The RAM worker obtains the dynamic misc minor for each sensor, refuses
an already active interrupt or mismatched ID and reads all registers
before the first write. A failed readback aborts that sensor. It disables
the interrupts it armed and restores the touched registers in reverse
order during normal cleanup. It leaves calibration, offsets, trim and
persistent configuration alone.

After 100 ms of warm-up a single process polls all three queues for
1.5 seconds. `DATA` requires a count within 10% of nominal, varying
XYZ samples, no malformed or nonmonotonic records and no power fences.
`CHECK` means to inspect those fields and preceding errors. Accelerometer
values are signed 12-bit counts with the low status bits removed. Gyro
and magnetometer values are signed 16-bit counts. The timing percentiles
are in nanoseconds from the primary IRQ to the completion of the read,
including the bus transaction and userspace scheduling. The earlier
[passive probe](sensor-probe.c) ran longer with a separate reader per
sensor. Do not infer a latency improvement from these different workloads.

## Offline checks

From this directory with `TREE` pointing to the patched 4.4 source and
`CC25` to the NDK ARM64 API 25 compiler, run the following.

```sh
sh test-pacific-lvs.sh "$TREE"
sh test-pacific-imu.sh "$TREE"
"$CC25" -std=gnu11 -O2 -mcpu=kryo -Wall -Wextra -Werror \
    -I"$TREE/include/uapi/linux/oculus" imu-settings.c -o /tmp/imu-settings
```

The host test injects an error after each individual control write,
checks restoration after failure and success, rejects active IRQs and
wrong IDs, and exercises packed event handling and timestamp statistics.
No sensor fusion, coordinate calibration or optical timing is inferred.
