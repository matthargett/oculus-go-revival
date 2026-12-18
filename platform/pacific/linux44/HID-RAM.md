# DualSense HID in a temporary Linux boot

The optional [HID probe](probe-hid.h) uses the Linux Bluetooth stack and
two encrypted BR/EDR L2CAP channels. It only processes the peer selected
by the management pairing probe. Neither BlueZ nor the kernel PlayStation
driver is required. The two raw HID channels are private to this worker.
The experiment does not install an input device or change the Android
controller bridge.

## Build

Follow [LAB.md](LAB.md) and [BT-RAM.md](BT-RAM.md). Supply the exact
six bytes of the intended controller address in HCI order (least
significant byte first). Keep all inputs and images local. The test
requires the Go's own controller identity, 3 Mbaud and no other workers.

```sh
python3 -B lab.py "$OUT" "$TREE" "$CC25" "$BACKUP" "$PRIVATE/pad.img" \
    --no-display --bt "$ROME" --bt-host "$LOCAL" --fast --pair "$PAD"
```

Use temporary boot only. The RAM system has no live ADB. It starts a
50-second inquiry about five seconds after the kernel starts. Read
the results in console-ramoops after the automatic restart.

## Hardware check

Use the intended DualSense only, with other Bluetooth hosts disconnected.
Pairing may change which host the controller tries next. The diagnostic
discards pairing state when it reboots. During the pairing window,
hold Create and PS until the light flashes rapidly. As soon as the
controller responds, release both buttons, move the sticks, press Cross
and the D-pad, squeeze the triggers, swipe the touchpad and rotate the
pad. The worker allows up to 3.5 seconds for both L2CAP channels to open,
then listens for 12 seconds unless the link fails.
The probe requests no lights or rumble for the first three seconds.
Look for cyan and a gentle 120 ms rumble after that. Observe the actual light and
vibration in person. Local send success cannot confirm either effect.

## First live result

On one Go EVT, Linux 4.4 completed SSP and opened both encrypted
channels. The initial build received 661 valid full reports over 833 ms,
660 advancing sensor timestamps and no CRC failures. The longest observed
gap was 3 ms. The wearer felt the rumble. The socket reset after 855 ms,
before button or touch activity was recorded. The wearer did not see cyan.

## Power comparison on one Go EVT

The same RAM image was used for both runs. The last CRC-valid battery
report placed the controller in the lowest capacity band in both. The
[Linux PlayStation driver](https://codebrowser.dev/linux/linux/drivers/hid/hid-playstation.c.html#1594)
interprets step 0 as 0–9%. Power state changed from discharging (0)
to charging (1) when external USB power was connected. Input still
traveled over Bluetooth in both tests.

| Observation | Battery alone | External power |
| --- | ---: | ---: |
| Time to open both encrypted HID channels after pairing | 81 ms | 78 ms |
| Time in the input loop | 1,578 ms | 12,000 ms |
| First to last full report | 1,555 ms | 11,977 ms |
| Valid full reports | 1,212 | 9,384 |
| Invalid reports | 0 | 0 |
| Advancing sensor timestamps | 1,211 | 9,383 |
| Longest delivery gap | 3 ms | 30 ms |
| Touch contacts / motion samples | 0 / 0 | 345 / 89 |

On battery, Cross, the left stick and gyro registered before the pad
ended the connection. The observer saw [HCI reason 0x13](https://www.bluetooth.com/wp-content/uploads/Files/Specification/HTML/Core-61/out/en/architecture%2C-change-history%2C-and-conventions/controller-error-codes.html)
before radio shutdown and no accepted host disconnect command. That
code identifies remote termination. It does not specify a battery fault.
The reset preceded the first scheduled light or vibration request.

On external power, Cross, D-pad, both sticks, both analog triggers,
touchpad motion and gyro registered. The wearer confirmed cyan light and
rumble. The loop finished normally. No disconnect was observed before
the diagnostic powered the radio off. Neither run received a host
Device ID request. Both runs validated the calibration response.

Check the controller charge before troubleshooting short connections.
This single comparison still needs a charged, unplugged repeat to isolate
the effect of battery level. It does not establish long-term reliability,
Android launcher input or reconnection after a reboot.

The display-disabled pairing image logged `mdss_mdp_clk: status stuck on`
during kernel startup in both trials, before Bluetooth initialization.
Both returned to Android with the two boot partition hashes unchanged.

## Interpretation

* The worker first accepts controller-initiated connections, then attempts
  the control and interrupt channels itself. Each accepted peer must
  match the selected address and meet Linux BT_SECURITY_MEDIUM.
  The new build gives incoming links a 15 ms head start per channel.
* A separate, bounded Service Discovery Protocol responder answers
  Device ID queries from the pinned address on PSM 1. This record
  describes the Go's measured USB ID (2833:0086). SDP can precede
  encryption. It exposes no HID controls. The
  [Bluepad32 SDP implementation](https://github.com/ricardoquesada/bluepad32/blob/main/src/components/bluepad32/bt/uni_bt_sdp.c)
  identifies host Device ID discovery as relevant to Sony reconnections.
  The response counters show whether a controller actually asked for it.
* An HCI event filter records authentication, encryption, link mode,
  and disconnect status up to 450 ms after HID closes, before radio
  shutdown. All codes are decimal. A missing event is -1. On this
  single-peer test, reason 19 means remote user termination, 22 means
  local host and 8 indicates timeout. Check for a host disconnect command
  and compare with the socket result. A reset alone cannot identify the
  initiating party. There is no ACL data logging.
* The first transaction requests calibration. An interrupt-channel output
  requests enhanced reports. Only full 78-byte report 0x31 with the expected
  HIDP input header and Sony CRC reaches the motion and button decoders.
  Compact reports are counted separately. A calibration CRC confirms
  receipt only. The diagnostic does not apply factory calibration data.
* `full`, `fresh` and `max_gap_ms` describe the received reports, changes
  in the onboard sensor clock and worst observed userspace delivery gap.
  `sticks` and `triggers` use left bit 0, right bit 1. `button_edges`
  records rising edges after the first sample. `held_or_pressed` also
  includes controls already held on the first report. Both use the order from
  [gamepad.h](../../../input/gamepad.h). Gyro and acceleration peaks
  are raw counts. Motion requires an absolute gyro axis above 128 counts.
  Touch motion uses the existing single-finger and scrolling logic.
  The battery step and power state are the two nibbles of status byte
  zero, recorded only after a valid full report.
* After live full reports with advancing timestamps, the worker requests
  lightbar control, cyan and the two-motor compatibility effect, then a
  stop. Negative output status means unattempted or failed. A disconnection
  can prevent stop delivery. No adaptive trigger or audio waveform is sent.

## Host checks

Run from this directory. The test injects packets, timing and output
errors without opening a Bluetooth socket.

```sh
cc -std=gnu11 -O2 -Wall -Wextra -Werror -I../../../input \
    test-pacific-hid.c ../../../input/pad.c ../../../input/gamepad.c \
    -lz -lm -o /tmp/pacific-hid-test
/tmp/pacific-hid-test
for t in bt-watch sdp; do
    cc -std=gnu11 -O2 -Wall -Wextra -Werror -pthread -I../../../input \
        test-pacific-$t.c -o /tmp/test-pacific-$t && /tmp/test-pacific-$t
done
```

The [Linux 6.6 driver](https://github.com/torvalds/linux/blob/v6.6/drivers/hid/hid-playstation.c)
provides the lightbar field layout. Input, touch and classic rumble reuse
the existing project sources.
