# Which audio components actually registered?

The machine driver's link table and the device tree show intended
connections. To check registration, this optional AVCS worker reads the
ASoC DAI, codec and platform component names while holding the ADSP online.
It mounts debugfs read-only, reads only the three component lists and
unmounts it. The sound card stays disabled. The worker never opens a PCM,
a mixer or codec registers.

The original 4.4 debugfs reader returned a truncated 4096-byte DAI list.
Rereading from a different offset cannot recover names beyond this point.
Use the [AVCS build](../README.md) first. Run the following commands from
this directory with absolute paths under the same private output directory.
The new `inventory` subdirectory must not already exist.

```sh
umask 077
python3 -B test.py
python3 -B expand.py "$OUT" "$TREE" "$CC25" "$DEST/inventory"
python3 -B pack-inventory.py "$LAB" "$DEST/inventory/query" "$TREE" "$CC25" "$BACKUP" "$FW" "$DEST/inventory.img"
python3 -B ../verify.py "$LAB" "$OUT" "$DEST/inventory/query" "$DEST/inventory.img"
```

The helper first requires a byte-identical rebuild of `soc-core.o`.
A private compiler overlay then changes only the size bound in
`dai_list_read_file` from one to four pages. It regenerates the module
symbol CRCs, requires them to match and replaces only this object in a
private thin archive. The original sources and build stay unchanged.

Follow the AVCS lab's off-head, temporary boot and recovery instructions,
substituting the verified `inventory.img` for `direct.img`. Never flash it.
Check the saved console with `python3 -B parse.py "$CONSOLE"`. Keep full
logs private. The parser requires both a successful AVCS lifecycle and a
complete inventory. It checks the byte count, fragment offsets and number
of names. A full 16 KiB DAI list or
4 KiB codec or platform list fails the test because it may be truncated.

This is one snapshot. Deferred drivers may appear later and some components
may need other devices that this lab intentionally keeps disabled. The lists
cannot establish a working DPCM route, a safe codec power sequence or audible
playback. ASoC invokes the WCD9335 codec probe even on a minimal machine
card. That probe writes analog defaults, starts jack detection setup and
can schedule CPE firmware loading. Verify the Pacific hardware isolation,
codec initialization and calibration before enabling a card.

## Pacific EVT result

The larger reader reported 251 DAIs (5,575 bytes), four codecs (82 bytes)
and 15 platforms (355 bytes). The list included `MultiMedia5`,
`tasha_rx4`, `tasha_codec`, `soc:qcom,msm-pcm-low-latency` and
`soc:qcom,msm-pcm-routing`. No TFA98xx codec registered.

The pinned 4.4 `fmt_single_name` uses a 32-byte buffer. Twenty-four Q6 DAIs
shared the same 31-character name, and three MI2S DAIs also shared a name.
Use the exact backend DT node to identify SLIMBUS_6_RX. A text search for
`msm-dai-q6-dev.16396` cannot resolve this ambiguity.
