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

## Exercise VP9 in a running Android 14 lab

The V4L2 enumeration is static. A VP90 entry alone cannot establish that the
Go firmware accepts a Profile 0 frame. The optional shell test queues a
single 1920 × 1080 key frame, checks the returned PTS and visible NV12 hash,
then flushes both queues. This bypasses Android MediaCodec entirely.

In the existing KGSL activities RAM lab, append `--venus-probe "$FW"` to
the `lineage_lab.py` invocation. The option accepts only the six verified
private Pacific Venus firmware fragments in that directory. It keeps the
Venus PIL node in both device trees. The supervisor selects only the
`venus_dec` V4L2 device by name, type and device number, and creates a
shell-only character device in recovery. The Android app namespace has no
decoder device. Omit the option to preserve normal isolation.

Build from this directory with the NDK compiler for ARM64 API 25 and
the prepared kernel tree. Keep local outputs outside the checkout.

```sh
"$CC25" -std=gnu11 -O2 -mcpu=kryo -Wall -Wextra -Werror -Wl,-s \
  -iquote "$TREE/include/uapi/linux" pacific-vp9.c -o "$PRIVATE/pacific-vp9"
python3 -B -m unittest test_venus_probe
python3 -B test-venus-fixtures.py ffmpeg
```

After verifying the temporary boot and thermal margin, use only the
outer recovery shell. Allow 15 s away from competing GPU tests. Keep
the existing monitor and return deadline active.

```sh
adb -s PACIFICRAM push "$PRIVATE/pacific-vp9" /data/local/tmp/pacific-vp9
adb -s PACIFICRAM shell 'chmod 0700 /data/local/tmp/pacific-vp9 &&
  /system/bin/toybox timeout -s KILL 12 /data/local/tmp/pacific-vp9'
```

Require a `VP90` session, 3,110,400 visible bytes with FNV-1a
`4059046ed677a725`, capture PTS 1.234567 s, `rc=0 flush=0 cleanup=0`
and exit zero. A single decoded frame says nothing about sustained
throughput, thermal headroom, browser integration or the OMX vendor HAL.
`gen-venus-vp9.py` regenerates the synthetic fixture using FFmpeg with
libvpx. Only the compressed frame is passed to the VIDC driver.

The dynamic API 25 build uses the recovery linker and libc. On the Go,
a static build with NDK 30.0.16248370 aborted before main on a
MADV_WIPEONFORK check in arc4random. No kernel change was needed.

On Linux 4.4.302-pacific, the recovery shell opened video32. Kernel logs
confirmed Venus firmware loading, reset release and the VIDC instance.
All three runs returned PTS 1.234567, 1920-byte stride, 1088 storage rows
and visible NV12 hash `4059046ed677a725` over 3,110,400 bytes. Queue
cleanup and flush returned zero. Wall times including setup and teardown
were 242.152, 96.875 and 100.363 ms. These are separate single-frame
invocations. They do not measure continuous playback or confirm a
MediaCodec, audio or Chromium path.
