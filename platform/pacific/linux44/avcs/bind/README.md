# Can Linux resolve the Go headphone DAI links?

The Linux 4.4 component lists collapse many Q6 DAIs to the same short
name. Test the actual ASoC binder with the exact Pacific DT nodes and
cancel registration before probing any component.

* The Qualcomm DPCM frontend uses `MultiMedia5`, the low-latency PCM
  platform and the standard `snd-soc-dummy` DPCM endpoint.
* The playback backend uses the SLIMBUS_6_RX node (device ID 16396),
  the PCM routing platform, `tasha_codec` and `tasha_rx4`.

The AVCS kernel invokes this one-shot check only after the DSP confirms
state 1 or 5. In the pinned `sound/soc/soc-core.c`,
`snd_soc_instantiate_card` binds both links, initializes RAM caches and
allocates an ALSA card. It calls `card->probe` before any component probe.
Our callback checks the linked devices and returns `-ECANCELED` on every
path. The normal error path frees the card. The board's machine node
remains disabled throughout. No PCM, mixer, clock, gain or GPIO setup is
requested by this check.

## Build and verify

Follow the [AVCS build](../README.md) first. Use the original Kbuild
output, including its unmodified ASoC core. Run from this directory with
absolute paths. The new `bind` directory must not already exist.

```sh
umask 077
python3 -B test.py
python3 -B build.py "$OUT" "$TREE" "$CC25" "$DEST/bind"
python3 -B ../pack.py "$LAB" "$DEST/bind/query" "$TREE" "$CC25" "$BACKUP" "$FW" "$DEST/bind/direct.img"
python3 -B ../verify.py "$LAB" "$OUT" "$DEST/bind/query" "$DEST/bind/direct.img"
```

The build pins both `soc-core.c` and the compiled object because the
callback order is essential. A different build or source version requires
a separate review. It also checks the diagnostic object's external
references and checks the return sequence in the object and final
kernel. These checks supplement source review.

Use the AVCS temporary boot procedure with the verified
`$DEST/bind/direct.img` only. Keep headphones disconnected and the
headset off-head. Never flash this diagnostic. After recovering the single
boot console, run `python3 -B result.py "$CONSOLE"`. The checker requires
matching links, cancellation with `-125`, no instantiated card and clean
ADSP shutdown. The worker's exit code alone covers only the AVCS lifecycle.

## What remains

Binding tests component lookup. It does not exercise DPCM routing, codec
power, DMA, speaker isolation, latency, Android audio APIs or audible output.
Do not remove the cancellation. A working wired card requires a separately
reviewed Pacific machine implementation. The WCD9335 probe initializes
analog registers and can schedule asynchronous CPE firmware loading.
The donor phone machine driver also enables lineouts. Verify board-specific
power isolation, headset calibration and channel mapping before any such
test.

Both Go 3.18 and the donor 4.4 machine drivers initialize
`msm_slim_6_rx_ch` to one. The stock Pacific `mixer_paths_tasha.xml`
selects two channels explicitly in the headphones path. The frontend
stream format alone cannot establish stereo on this backend.

## On-device result

On the Pacific EVT RAM boot, MM5 resolved to SLIMBUS_6_RX (16396) and
`tasha_rx4`. The callback logged `matched=1 register_rc=-125 instantiated=0`.
The DSP released cleanly with no observed crashes and the worker exited
successfully. Both boot partition hashes matched on return.
