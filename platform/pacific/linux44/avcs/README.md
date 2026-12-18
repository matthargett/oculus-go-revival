# Does the Go audio DSP answer APR?

The original ADSP probe checks PIL loading and subsystem state. Neither
confirms that the audio services can answer an APR request. This standalone
host tool adds one read-only audio service query to the same isolated
Linux 4.4 RAM boot. Keep all firmware, images and complete logs private.

## Build and check

Use the same host toolchain, trusted completed Kbuild output and original
Go boot header as the ADSP lab. Set `LAB` to `platform/pacific/linux44`,
`OUT` to the completed kernel output, `TREE` to its source, `CC25` to the
NDK arm64 Clang wrapper, `BACKUP` to the original boot image and `FW` to
the Go vendor firmware directory. Choose a new private directory outside
the kernel tree as `DEST`. Python 3.9+ and roughly 170 MiB of scratch space
are required. Run in this directory.

```sh
python3 -B test.py
python3 -B links.py "$LAB" "$OUT"
bash build.sh "$LAB" "$OUT" "$TREE" "$CC25" "$BACKUP" "$FW" "$DEST"
python3 -B verify.py "$LAB" "$OUT" "$DEST/query" "$DEST/direct.img"
```

The tool first requires a byte-identical baseline relink using the existing
thin archive, linker script, Kbuild flags and tools. It links one extra
built-in object into a second image. Both links regenerate kallsyms and
sort the exception table. The input tree, configuration, module signature
policy and original Kbuild output stay unchanged. The private output
contains symlinks back to the build tree. The packed image hash can vary
with cpio file mtimes. Verify the exact candidate before a test.

Both Pacific DTBs must match the existing ADSP-only isolation exactly.
The check requires the sound card disabled, a fixed command line, a static
init and worker, only the pinned eight Go firmware files, and no block
device nodes. No display, USB, radio, storage or extra GPIO setup is added.

## One temporary boot

Follow the project RAM lab's off-head, unlocked-device, slot, battery and
both boot-hash checks. Leave headphones disconnected. Only after verification,
use `fastboot -s "$SERIAL" boot "$DEST/direct.img"`. Never flash the image.
The test has no ADB connection during the RAM boot. The ADSP worker has
a 25-second deadline. PID 1 has an independent 95-second deadline and
requests a restart to Android. Recheck both boot hashes and collect the
previous console as described in the ADSP lab. Check a single saved boot
using `python3 -B check-result.py "$CONSOLE"`.

The test creates one owner-readable attribute only for a Pacific CNC or
EVT with the sound card explicitly disabled and the Go ADSP loader present.
While holding its own ADSP reference, the worker waits for 20 consecutive
online samples, requests one state query, checks for crashes and releases
its reference even if the query fails. This uses the kernel's existing
`q6core_is_adsp_ready()` request and response handler. No raw APR commands,
audio routing, PCM streams or mixer settings are added.

On the EVT unit the pinned 4.4 build returned `AVCS_GET_STATE=1` via APRv2
over SMD. The DSP stayed online for all 20 samples with zero recorded crashes
and returned to OFFLINE. State 1 means services and static modules ready.
State 5 means all modules ready. Zero can also indicate failure or timeout.
The earlier firmware-only console fails this stricter check. These results
leave card registration, dynamic modules and playback untested.

## Card registration risks

`links.py` decodes AArch64 relocations from the compiled machine object using
the pinned 176-byte `snd_soc_dai_link` layout. In both Go DTBs, all required
platform names matched the 113 compiled links. Two potential probe blockers
remain before using the donor machine driver.

* Primary MI2S playback and capture require `msm-dai-q6-mi2s.0`. Both Go
  trees declare MI2S controller IDs 1, 2 and 3 only. The original Go machine
  driver uses tertiary MI2S capture. Confirm unresolved CPU DAIs at runtime.
* Quaternary playback requires `tfa98xx.7-0034`. Both Go boards lack that
  codec and its reset property. Avoid fabricating a pin. Removing this
  link alone would leave the primary MI2S references.

A wired route can instead target MultiMedia5 on `msm-pcm-dsp.1`,
SLIMBUS_6_RX (16396), `tasha_rx4` and AIF4. The phone machine driver's
`msm_audrx_init` enables four lineout widgets and submits AFE/ANC setup.
It is unsuitable for a passive registration test. Keep the Pacific amp
GPIOs and PA boost inactive, and verify hardware state before any further
test. The Go headphone calibration and board routing are device-specific.
