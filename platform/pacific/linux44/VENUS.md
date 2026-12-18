# Venus decoder sessions in RAM

Use the preparation and recovery checks in [LAB.md](LAB.md) on an
unlocked Pacific. Put the Go's own `venus.mdt` and `venus.b00` through
`venus.b04` from `/firmware/image` together in a private directory
`$FW`. Keep the firmware, lab image and raw console private. Use
`$PRIVATE` for a local directory outside the checkout.

From this directory, build a separate image with the display off.

```sh
python3 -B lab.py "$OUT" "$TREE" "$CC25" "$BACKUP" "$PRIVATE/venus.img" \
    --venus "$FW" --no-display
```

With the intended Go verified in fastboot and a physical recovery path,
use only a temporary boot. Leave the active slot and both boot partitions
alone. The screen can stay dark and Android services are absent during
the test. Collect the previous boot's `console-ramoops` immediately
after Android returns.

```sh
fastboot -s "$SERIAL" boot "$PRIVATE/venus.img"
```

## What to look for

Filter the previous console locally with
`grep -E 'pacific-lab: (started|venus|worker)|qcom,venus|msm_vidc'`.
Check the kernel version, Venus firmware startup and a clean worker exit.
For each codec require a separate open, the requested compressed format
and NV12 read back at 1920×1080 with nonzero plane sizes, then both
successful session lines.

```text
pacific-lab: venus HEVC session rc=0 close=0
pacific-lab: venus H264 session rc=0 close=0
```

A worker can log an error and still exit normally. A deadline, VIDC
error, missing session or nonzero return needs investigation. The kernel
can reuse its initialized core for the second session.

The probe follows the `venus_dec` sysfs link name and reads the device
number dynamically. It checks the V4L2 driver, card, capabilities and
input and capture formats. The pinned driver's format list is static.
Opening initializes the Venus core. Setting the compressed format in
`drivers/media/platform/msm/vidc/msm_vdec.c` checks the firmware codec
mask and waits for the session to open. Frame-size limits are optional
driver reports.

## Limits and next test

The probe queues no buffers. Success establishes session negotiation
only. It cannot establish decoded pixels, profile or bitrate support,
stereo presentation, zero-copy import, sustained playback or audio.

This downstream driver lacks the usual V4L2 `QUERYBUF` and `mmap`
path in `msm_v4l2_vidc.c`. Its USERPTR path in `msm_vidc.c` uses
Qualcomm ION file descriptors and offsets in plane metadata. Passing
a host pointer alone cannot supply those buffers. For a decode test,
use a compatible codec stack, select the hardware decoder explicitly,
feed a known clear HEVC sample and compare output timestamps and the
visible, stride-corrected NV12 planes with reference frames. Verify
audio routing and playback separately.

Run the mocked host tests without firmware or hardware.

```sh
cc -std=gnu11 -Wall -Wextra -Werror -O2 test-pacific-venus.c -o /tmp/pacific-venus-test
/tmp/pacific-venus-test
```
