# Pacific wired playback, offline only

The 4.4 [bind test](../bind/README.md) resolved MultiMedia5 and
`tasha_rx4`. That leaves the channel order, clock IDs and analog routes
unchecked. The phone machine driver enables four lineouts and includes
unrelated MI2S links. Selecting the unqualified Android low-latency path
would send MM5 to the speaker backend.

This directory provides a **non-registering** [ASoC card candidate](pacific-wired.c)
and checks the Pacific-specific wiring. The candidate uses two playback
links, no capture, no external amps and no machine mixer controls. Its
probe always cancels before component probing. Both stream startups
always refuse access. It has no registration or initialization hook.
The [slot fix](slots/README.md) addresses a separate allocation failure.
Both changes leave the codec off and play no audio.

## Reproduce

Include the Pacific audio audit from #48 and the amplifier checks from
#95. For a standalone checkout on the #95 base, point PYTHONPATH at
`platform/pacific/linux44` in the #48 checkout for `audio_audit.py`.

Use the trusted [AVCS inputs](../README.md), Python 3.9+, a host C
compiler and a fresh private output path. `STOCK` is the Go 3.18 kernel
source and `TREE` is the prepared 4.4 source. Supply both unmodified
3.18 Pacific DTBs as `CNC` and `EVT`. `GO_SYSTEM` is a stock system tree
containing `etc`, or a raw system image with Python `dissect.extfs`.
Do not publish those inputs. Run from this directory.

```sh
python3 -B audit.py "$STOCK" "$TREE" "$OUT" "$GO_SYSTEM" "$CNC" "$EVT"
python3 -B test.py "$TREE" "$OUT"
python3 -B build.py "$OUT" "$TREE" "$CC25" "$DEST/wired"
```

The test rejected 16 mixer edits, three DAPM edges and 16 board edits,
including aliases, another backend, channel reversal, extra volume
settings, supply changes and a speaker route. It compiles the C callbacks
with host stubs and tests both board models, PCM negotiation, callback
errors and all 169 ordered RX slot pairs. The arm64 build checked for
unexpected imports, exports and init sections and verified both refusal
paths in machine code. It creates a private object only.

## What matches

* The original and ported CNC and EVT DTBs use the same two audio clock
  names. Their numeric IDs changed. `wcd_clk` maps to `clk_audio_pmi_clk`
  (0xb7ba2274 to 0xcbfe416d) and `wcd_native_clk` to `clk_audio_ap_clk2`
  (0xf0fbaf5b to 0x454d1e91). Use the target kernel's bindings. The reset
  provider also changed node names. Resolving the phandle finds GPIO64
  on both, with IRQ on GPIO54.
* All five static supplies resolve to PM8994 S4 at 1.8 V. The 9.6 MHz
  clock provider references PM8994 GPIO15 and a GPIO69 `spkr_i2s` pin
  group. The jack polarity selector uses PM8994 MPP2. The actual external
  amp enables are separate active-high GPIO59/60. See [shared display
  rail and isolation](../passive/README.md).
* The regular low-latency FE is MM5 on PCM DSP 1. Playback is fixed to
  48 kHz stereo PCM16. The backend is SLIMBUS_6_RX, Q6 device 16396,
  `tasha_rx4`, AIF4. Stock orders RX2 before RX3. The driver appends
  these ports to a list and returns them in insertion order. With RX
  slots starting at 144 that means **146 then 147**. The candidate
  rejects every other pair before passing the map to Q6.
* Both driver sources contain the expected literal DAPM routes. Following
  only unconditional and selected mux edges from RX2 or RX3 reaches
  the corresponding headphone output and its ANC branch. The codec
  explicitly disables the ANC pins at initialization. The audit checks
  source text and the two selected XML paths. It cannot establish live
  mixer state, evaluate generated routes or measure jack insertion.

## Gates that must stay closed

The Tasha probe itself programs analog registers and can start CPE
firmware work. The common routing and codec components can expose other
mixer controls, including controls that reconnect lineouts. A two-link
card alone cannot enforce isolation. The stock trees also declare
SoundWire speaker children. Keep machine registration disabled.

A separate reviewed implementation must restrict component controls and
DAPM endpoints, prove both amplifiers isolated, handle MCLK and AFE
setup, verify jack insertion and removal, and apply the correct Go
headset calibration. The audit checks existence of headset ACDB ID 10
and the calibration file. It cannot prove that any calibration was
applied. The shared display boost must remain under normal regulator
management. Bench validation needs a known dummy load, measured output
levels and automatic mute on fault or removal before any listening test.
