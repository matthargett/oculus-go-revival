# Check the Q6 playback channel map without opening a stream

The [frontend lab](../frontend/README.md) registered the Go's low-latency
MultiMedia5 PCM. The stock [wired route](../wired/README.md) needs RX2
then RX3 on SLIMBUS_6_RX. Check whether the real 4.4 Q6 DAI accepts that
order before any work on clocks, calibration or the analog codec.

## Boundary

This **standalone RAM diagnostic** adds a second, internal playback
link for Q6 device 16396. The two CPU DAIs end at separate registerless
widgets. They have no connecting mixer route. Both codec endpoints and
the backend platform use ASoC's dummy driver. There is no physical codec
link, routing platform, capture PCM, devtmpfs or sound device node.
Both machine startup callbacks return `-EPERM`. Keep the original Go
sound card disabled. Use this test only with the isolated AVCS worker.

The Linux DAI implements `set_channel_map` but lacks a getter. Its setter
copies values into the host's per-DAI memory. It does not start an AFE
port. The [private diagnostic patch](check-map.patch) compares that entire
allocation against zero, then against a zeroed reference with just the
channel count and ordered 146/147 pair set. The comparison uses the
driver's own type. An active port bit or any other difference fails it.
On this build the allocation is 112 bytes. The patch also prevents route
creation from hiding allocation failure and clears the driver pointer
on removal of the tested DAI.

Both PCMs must be unopened with no connected DPCM clients before and
after the standard map call. The card is then unregistered and the probe
checks removal of the Q6 private data. Nothing asks the DSP to open or
start a port, reserves physical SLIMbus channels or submits PCM data.
A passing result says nothing about the DSP receiving the mapping,
hardware playback or output latency.

## Reproduce offline

Use the trusted [AVCS inputs](../README.md), its exact baseline relink
and an unused private destination. Keep all binaries and complete logs
private. The [frontend pins](../frontend/pins.txt) and AVCS build tools
are required. Run from this directory.

```sh
umask 077
python3 -B test.py "$TREE"
python3 -B build.py "$OUT" "$TREE" "$CC25" "$DEST/map"
python3 -B ../pack.py "$LAB" "$DEST/map/query" "$TREE" "$CC25" "$BACKUP" "$FW" "$DEST/map/direct.img"
python3 -B audit.py "$CC25" "$OUT" "$DEST/map/query"
python3 -B ../verify.py "$LAB" "$OUT" "$DEST/map/query" "$DEST/map/direct.img"
```

The build requires a bit-exact baseline driver. It applies the patch
to a private Clang overlay and replaces exactly one object in a private
thin archive. The other addition is the one-shot AVCS probe. Neither the
kernel tree nor the original Kbuild output changes. The audit checks
the setter's instruction words and external call targets against the
baseline, the observer's dependencies, both startup refusal instructions,
the probe's imports and all 10,162 exported symbol CRCs.

The host test compiles the actual setter, checker and idle predicates with
mock kernel objects. It exercises 169 slot pairs, extra memory changes,
an incorrect driver, invalid buffers, open streams and connected clients.
The parser rejects 19 malformed synthetic transcripts.

## One temporary boot

Use the [AVCS procedure](../README.md) off-head with the headphone jack
empty. Recheck battery, bootloader state, slot and both boot hashes.
Use only the verified temporary image. Never flash. USB and display
are absent in this lab. The earlier MM5-only probe requested reboot by
7.233 seconds. Worker and PID 1 deadlines are 25 and 95 seconds.

After Android returns, verify both boot hashes and run
`python3 -B result.py "$CONSOLE"` against one saved console. The expected
43 control descriptors comprise the earlier 42 and one Q6 drift control.
No control is written. Review other kernel diagnostics separately.

## Go hardware result

On RAM boot 154 the Pacific EVT reported the DSP online at 5.071 s.
Both disconnected links registered and exposed 43 controls. At 7.078 s
the initial zero state, map setter and exact 146/147 comparison each
returned zero. Both PCMs were idle and the Q6 driver data was released
at unregister. The DSP was offline at 7.222 s. Both original boot hashes
matched after Android 7.1.1 returned. This check stops at the host state.
