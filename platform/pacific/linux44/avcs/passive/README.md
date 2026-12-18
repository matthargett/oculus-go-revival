# Which lines can isolate the Pacific speaker amplifiers?

Both Pacific DTBs connect `sound-9335/pa-vdd-supply` and DSI0
`bl_ic-supply` to the same PMI8994 boost regulator. The DSI panel power
sequence lists `bl_ic`. Forcing this regulator off during a wired audio
test could disturb the display. An enabled rail alone also cannot show
that either speaker amp is active. Do not force it on or off.

The independent left and right enable signals are active-high TLMM
GPIO59 and GPIO60. The original Go driver selects the active or suspend
pinctrl state as a pair. Both compiled DTBs select output-high for active
and output-low for sleep. With the machine card disabled, neither state
is guaranteed to have been selected.

## Read-only checks

Use the same trusted inputs and private output location as the
[AVCS lab](../README.md). The host check parses both original DTBs and
rejects ten intentionally invalid wiring cases. The optional build
produces one object and checks the pinconf driver sources and the object's
imports. It does not relink a kernel or build an image.

```sh
python3 -B wiring.py "$LAB" "$OUT"
python3 -B build.py "$OUT" "$TREE" "$CC25" "$DEST/passive"
```

The separate `regulator-state` shell script queries only the kernel's
regulator name, state and user count as UID 2000 inside the software-only
4.4 RAM guest. It writes nothing. A missing or unreadable attribute is
inconclusive. These fields describe the regulator driver and do not
measure actual rail voltage or identify the consumers that took votes.

In a reviewed isolated RAM image, include `pacific-pa-sense.o` as a
built-in object at final kernel link. Keep the existing disabled card and
the normal image verification and temporary boot protections. The object
installs no device or command interface. Its delayed work samples the two
named groups roughly 1, 4 and 22 seconds after late initialization. An
earlier reboot can omit the later samples. Look for `pacific-pa:` in the
saved console. On boot 156 the verified kernel included this
object and ran a static init for 24 seconds. Both board variants kept
LPASS, the card, storage, display, USB and charging disabled. The EVT
unit logged three results before rebooting at 26.33 seconds.

| Kernel time | GPIO59 output / input | GPIO60 output / input |
| ---: | ---: | ---: |
| 3.321 s | −22 / 1 | −22 / 1 |
| 6.330 s | −22 / 1 | −22 / 1 |
| 24.400 s | −22 / 1 | −22 / 1 |

These readings show both output enables clear. The input value of 1
describes pin direction alone. This test does not measure a high level.
The existing mdss_mdp_clk stuck-on warning appeared before PID 1 ran.
Both boot hashes matched their initial values on return to Android.

The `output59` and `output60` fields use this driver's `PIN_CONFIG_OUTPUT`
query. It checks the output-enable bit and reads the input sense bit.
A value of 0 or 1 means output-enabled with low or high sensed level.
A negative value is an error. When the direction is input, the output
query returns -22 and `input59` or `input60` returns 1. These queries
cannot prove mux selection, the output latch value, external amplifier
state or electrical isolation. They neither request nor configure pins.

No result authorizes speaker or headset playback. Independent hardware
isolation, a known load, valid headset detection, Pacific calibration,
review of WCD9335 analog startup and a fail-closed wired route remain
necessary before connecting an analog stream.
