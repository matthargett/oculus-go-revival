# Can the Go DSP accept silent PCM buffers without a physical route?

An AVCS reply establishes DSP service readiness. This optional check opens
a single low-latency Q6 Audio Stream Manager (ASM) session and tests the
shared memory and buffer-return path. The machine card stays disabled.
No Android audio service or ALSA PCM device is involved.

## Scope and safeguards

The stock Go `msm-pcm-q6-v2.c` playback driver uses
`q6asm_open_write_v3` and `q6asm_media_format_block_multi_ch_pcm_v3`.
The diagnostic uses those interfaces and the kernel's regular ION client.
It deliberately skips physical stream registration. The ASM endpoint is
the DSP's device matrix without any ADM mapping to an AFE port. The
isolated RAM boot has no sound card, audio policy, mixer client or custom
calibration. Keep the headset off-head with headphones disconnected.

The worker holds the ADSP online. After a positive AVCS reply the kernel
uses the existing one-shot guard and starts this check. One 4096-byte
uncached allocation holds four slots. Each slot is independently zeroed
and checked before submitting 240 stereo frames of signed PCM16 at 48 kHz.
Each submission waits up to 750 ms for the matching WRITE_DONE event
and buffer ownership before submitting the next. The diagnostic stops
on the first failure. A failed CLOSE leaves the client and mapping in
RAM until teardown to avoid recycling a buffer still owned by the DSP.

The build pins both the source and compiled Q6ASM and audio ION objects.
It checks the diagnostic's imported functions, including the absence of
direct physical routing, mixer and GPIO calls. These checks supplement
review of the call path. Use only the verified card-disabled AVCS RAM
configuration with its fixed worker and reboot deadlines.

## Build and check

Run the [AVCS build](../README.md) first and use the original Kbuild
output. From this directory run with absolute paths. The new `asm` output
directory must not already exist.

```sh
umask 077
python3 -B test.py
python3 -B build.py "$OUT" "$TREE" "$CC25" "$DEST/asm"
python3 -B ../pack.py "$LAB" "$DEST/asm/query" "$TREE" "$CC25" "$BACKUP" "$FW" "$DEST/asm/direct.img"
python3 -B ../verify.py "$LAB" "$OUT" "$DEST/asm/query" "$DEST/asm/direct.img"
```

Follow the AVCS temporary RAM boot procedure using only the verified
`$DEST/asm/direct.img`. Never flash the diagnostic. Once back in Android,
check the saved console with `python3 -B result.py "$CONSOLE"`. The worker
exit code by itself reports only the AVCS lifecycle. Keep images,
firmware and full logs private.

## Interpretation

A pass shows that the host submitted four zero buffers and regained each
one through DSP callbacks. The callback API lacks a payload size, so the
diagnostic avoids reading a raw DSP status word from an unchecked payload.
A returned buffer alone cannot establish rendering. The four 240-frame periods contain 20 ms of input.
No latency measurement is made. This check leaves audible output,
channel separation, synchronization, hardware routing and Android audio
support untested.

## Pacific EVT and the disconnected device matrix

In the first test the low-latency open, format, buffer mapping and run
requests succeeded. The first 960-byte input did not return within the
750 ms deadline. Close and ADSP shutdown succeeded. No period was confirmed
on this path. A disconnected device matrix may apply backpressure.
The donor kernel's `q6asm_callback` also logs a misleading short-payload
warning on ordinary successful eight-byte command replies. Its error
condition combines a valid length and a nonzero DSP status, so the
`else` branch includes a zero status.

## Optional memory-to-memory PCM check

Use a separate private build to test DSP buffer flow independently of the
device matrix. The Go kernel's `ASM_STREAM_CMD_OPEN_READWRITE_V2` supports
separate memory input and output endpoints. The diagnostic requests PCM
on both sides, without postprocessing or per-frame metadata. It queues a
receive buffer before submitting 3,840 bytes of PCM silence and end of
stream. The receive page starts with a nonzero sentinel. Only the source
page can be submitted to the DSP as input. No capture hardware is involved.

```sh
python3 -B build.py --memory "$OUT" "$TREE" "$CC25" "$DEST/ram"
python3 -B ../pack.py "$LAB" "$DEST/ram/query" "$TREE" "$CC25" "$BACKUP" "$FW" "$DEST/ram/direct.img"
python3 -B ../verify.py "$LAB" "$OUT" "$DEST/ram/query" "$DEST/ram/direct.img"
```

Use the same off-head, verified temporary boot procedure with
`$DEST/ram/direct.img`. Check the console with
`python3 -B result.py --memory "$CONSOLE"`. The readback must fit within
the requested region, report a successful READ_DONE status, contain whole
stereo frames and match the zero pattern. Only a full 3,840-byte readback
counts as a complete round trip. This interface does not select the
low-latency matrix mode.


The Pacific EVT run verified all 3,840 zero bytes at offset zero in the
separate receive buffer, with both WRITE_DONE and READ_DONE, status 0,
successful CLOSE and a clean ADSP shutdown. That is 960 stereo PCM frames
returned through Q6ASM and ION. The disconnected low-latency matrix case
above still lacks a confirmed buffer return.
