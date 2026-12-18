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

## Session-only mode

Without `--decode-frame` the probe queues no buffers. Success establishes session negotiation
only. It cannot establish decoded pixels, profile or bitrate support,
stereo presentation, zero-copy import, sustained playback or audio.

This downstream driver lacks the usual V4L2 `QUERYBUF` and `mmap`
path in `msm_v4l2_vidc.c`. Its USERPTR path in `msm_vidc.c` uses
Qualcomm ION file descriptors and offsets in plane metadata. Passing
a host pointer alone cannot supply those buffers.
The pinned kernel reports an empty nonblocking event queue as
`ENOENT`. Its buffer queue uses `EAGAIN`.

Run the mocked host tests without firmware or hardware.

```sh
cc -std=gnu11 -Wall -Wextra -Werror -O2 test-pacific-venus.c -o /tmp/pacific-venus-test
/tmp/pacific-venus-test
```

## Verify a decoded 1080p frame

Add `--decode-frame` to the isolated Venus build.

```sh
python3 -B lab.py "$OUT" "$TREE" "$CC25" "$BACKUP" "$PRIVATE/venus.img" \
    --venus "$FW" --no-display --decode-frame
```

Use the same temporary boot and private console collection procedure.
The second worker opens a fresh decoder for each codec. It uses the
Pacific VIDC USERPTR convention with one uncached ION system heap
DMA-BUF per plane and an 80 MiB allocation cap per session. It queues
one complete Annex B IDR access unit with EOS, waits for the compressed
input and NV12 capture buffers, flushes both queues and checks cleanup.

The fixtures show four colored rectangles. The H.264 CABAC fixture
inverts the HEVC colors so a stale frame cannot pass. Both have a
1920-byte stride. Venus places the UV plane after 1088 luma scanlines
at byte 2,088,960. Hash 1080 visible Y rows followed by 540 UV rows,
excluding the extra eight Y rows, four UV rows and allocator padding.
Require all 3,110,400 visible bytes to match the FFmpeg reference hash,
a capture PTS of 1.234567 s, `rc=0 flush=0 cleanup=0` for each codec
and a clean second worker exit.

| Codec | Compressed bytes | NV12 FNV-1a 64 |
| --- | ---: | --- |
| HEVC | 2,036 | `d71bbd840a4aadb1` |
| H.264 | 479 | `d3246b6c5c0e3725` |

The pinned 4.4 kernel returns `ENOENT` from nonblocking `VIDIOC_DQEVENT`
when no events are pending. Empty `VIDIOC_DQBUF` returns `EAGAIN`.

Verify the embedded samples on a host with FFmpeg. Regeneration also
requires libx264 and libx265. Different encoder versions can change the
compressed output and reference values.

```sh
python3 -B test-venus-fixtures.py ffmpeg
python3 -B gen-venus-fixtures.py ffmpeg > /tmp/venus-fixtures.h
```

A matching capture confirms one 8-bit intra frame and timestamp per
hardware decoder session. It does not establish inter-frame prediction,
high bitrate or sustained playback, Android MediaCodec, zero-copy GPU
sharing, display, stereo interpretation or audio.
