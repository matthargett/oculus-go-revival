# Pacific wired headphone readiness

Run the audit in this directory on the build host. It reads trusted local
copies and runs the kernel build's host `dtc`. It creates no boot image,
writes no mixer controls and needs no device. Point `GO_SYSTEM` at the
directory containing `etc` and `vendor`, or a local raw `system_b.img` with
the optional Python package `dissect.extfs`. Keep the system files,
firmware and live DTB private. Omit the last option if unavailable.

```sh
python3 -B test_audio_audit.py
python3 -B audio_audit.py --out "$OUT" --system "$GO_SYSTEM" --stock-dtb "$PRIVATE_EVT_DTB"
```

Success means the checked inputs agree with the Pacific baseline and the
RAM lab still isolates audio. Review findings can coexist with a successful
audit. Neither card registration nor playback follows from an offline pass.

## What blocks playback

- Both 4.4 board DTBs and the original EVT DTB describe a 9.6 MHz Tasha
  WCD9335 codec with reset GPIO64 and interrupt GPIO54. The RAM lab disables
  `/soc/qcom,lpass@9300000` and `/soc/sound-9335`, including when graphics,
  IMU and Venus are retained. A current 4.4 capture reports no sound cards.
- The Go ADSP ELF32 manifest has 11 program headers. The MDT plus seven
  file-backed load segments total 10,541,254 bytes. The largest, b08, is
  6,441,656 bytes. The normal 2 MiB cpio and per-file limits cannot stage
  them. In `drivers/soc/qcom/peripheral-loader.c` the loader skips file
  requests for the zero-file-size b07 and b10 and zero-fills memory. The
  relocatable loads span 26 MiB. Stock logs place them at 0x8ea00000 to
  0x90400000 within the shared 45 MiB peripheral reservation. This leaves
  allocation and authentication to verify at runtime.
- The 4.4 MSM8996 Kconfig selects APRv2 over SMD, as the original Go did.
  The 4.4 QDSP6V2 interface declares a GLINK dependency. Check the actual
  APR transport and DSP response before changing Kconfig.
- In `sound/soc/msm/msm8996.c`, the common quaternary MI2S playback link
  names the phone's `tfa98xx.7-0034` codec. Pacific lacks that device and
  the reset property that switches the link to a stub. The reference
  survives in the built object. An absent codec DAI can defer the entire
  card in `sound/soc/soc-core.c`. This is a predicted blocker. Confirm the
  missing component at registration. Review removing the unused link and
  HTC amp initialization for Pacific only. Never invent a reset pin.

## Staged verification

1. Start with a dedicated RAM-only ADSP test. Retain only the named LPASS
   PIL node among disabled DSP loaders. Keep the card, storage and other
   subsystems isolated. Stage private signed Go firmware using an exact
   manifest, a separate payload budget and checked initrd bounds. Check
   for automatic startup before any loader request. Require PIL ready,
   an APR reply, clean timeout handling and a return to the original slot.
2. With the machine driver reviewed, test card registration without a
   stream. Check SLIMbus addresses, Tasha, the PCM and control inventory
   and the Headset Jack insertion/removal events. Match card and device
   names dynamically. The stock EVT log showed a transient missing
   `tasha_vifeedback` DAI before successful card registration. Distinguish
   deferred probing from a persistent failure.
3. Keep both external speaker amps (GPIO59 and GPIO60) and the PA boost
   inactive. Verify that state independently before playback. The stock
   primary policy defaults to Speaker. Explicitly restrict the diagnostic
   to wired headphones with a test load attached. Reject mixed routes,
   missing calibration, uncertain jack state or speaker fallback. The Go
   XML selects 48 kHz stereo PCM16, headphone ACDB ID 10, and the
   `deep-buffer-playback headphones` or `low-latency-playback headphones`
   route (MultiMedia1 or MultiMedia5). Both use SLIMBUS_6_RX, DAI 16396,
   `tasha_rx4` and AIF4. Plain playback selects SLIMBUS_0_RX.
4. Test silence first. Measure channel isolation and output level into a
   dummy load with short attenuated left/right pulses before listening.
   Stop and mute on removal or timeout. Check for underruns, close and
   reopen, then measure decoded movie A/V drift over several minutes.
   Capture actual output. PCM writes alone prove no audible result.
