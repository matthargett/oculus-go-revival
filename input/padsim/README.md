# padsim

Lab only. `padsim` plays simulated game controllers on a headset that has
none connected, so that the kernel's HID drivers, Android's input stack and
the browser's Gamepad API can be exercised with known input. It writes HID
reports to `/dev/uhid` descriptors and input events to `/dev/uinput`
descriptors that another program opened for it. A script (a "timeline")
decides every value, so two runs send the same bytes.

It has run against the headset's 4.4 kernel in an emulated machine
([qemu/README.md](qemu/README.md)), not on the headset and not under
Android. What was run is listed under [Tests](#tests); what was not is
listed under [Not run anywhere](#not-run-anywhere).

## Build

```
ANDROID_NDK_HOME=/path/to/android-ndk-r28c ./build.sh    # host, arm64, tests
./build.sh --host                                        # host and tests only
```

`build.sh` fetches 23 files of the Android Compatibility Test Suite by the
hashes in [descriptors/cts.lock](descriptors/cts.lock) into `build/cts/`,
generates `build/gen/cts_rdesc.h` from them, builds `build/padsim-host`
and the static arm64 `build/padsim`, and runs the tests. A second run finds
the files in `build/cts/` and needs no network. Without `ANDROID_NDK_HOME`
the NDK is looked for at `../../govr/toolchain/android-ndk-r28c`, as the
other build scripts of this directory do. The arm64 build has no `-mcpu`,
because the same file is meant for the headset and for emulated guests.

## Command line

```
padsim --uhid FD[,FD...] --uinput FD[,FD...] [--dir DIR]
       [--test-descriptors [--test-removal-ms N]]
padsim --dump 'MODE LINE' [--get ID[,ID...]] [--ms N]
padsim --list
```

### Descriptors and privileges

`padsim` opens no device node. The strings `/dev/uhid`, `/dev/uinput` and
`/dev/input` are in none of its sources and in neither binary (a test
checks). Whoever starts it does this, as root:

1. Open `/dev/uhid` read-write once per `--uhid` number, and `/dev/uinput`
   read-write once per `--uinput` number, without close-on-exec. The lab
   pool is four uhid and three uinput descriptors. Fewer are accepted; a
   mode that needs more than the pool is refused with `bad-mode
   reason=pool`. A Steam Controller takes two uinput descriptors.
2. Start `padsim` with the numbers, for example
   `padsim --uhid 3,4,5,6 --uinput 7,8,9`.

The starter may drop privileges itself before the `exec`, or leave it to
`padsim`. At start `padsim` does the following, in this order:

1. It checks that every listed number is an open descriptor above 2 and
   that none is listed twice. Otherwise it prints `descriptor N is not
   open` or the usage and exits with status 2.
2. It sets the uhid descriptors non-blocking and all pool descriptors
   close-on-exec, and closes every other descriptor above 2.
3. If its effective user is root: `setgroups(0)`, `setgid(2000)`,
   `setuid(2000)`. A failure ends it with status 1. If it was started as
   another user it keeps that user and its groups.
4. `prctl(PR_SET_NO_NEW_PRIVS, 1)`, then `prctl(PR_SET_DUMPABLE, 0)`.
5. It prints one line to standard error, for example
   `padsim: uid=2000 gid=2000 groups=0 no_new_privs=1 uhid=4 uinput=3 dir=/data/local/tmp/apptest`,
   and starts polling. The values are read back from the kernel
   (`getuid`, `getgid`, `getgroups`, `prctl(PR_GET_NO_NEW_PRIVS)`). This
   line is the only place to check `no_new_privs` on the headset:
   `/proc/<pid>/status` of Linux 4.4 has no `NoNewPrivs:` line (MEASURED in
   `qemu/expected/sony.txt`, step `status`).

`padsim` does not exit by itself. `SIGTERM`, `SIGINT` and `SIGHUP` make it
remove every pad, wait until the kernel has removed them, write `exit
signal=<n>` to `pad-log` and exit with status 0 (MEASURED under qemu: 236
to 245 ms for a DualShock 4 and a Steam clone, `/dev/input` back to what it
was although the starter still held the pool). `SIGKILL` cannot be caught. The kernel then removes the devices when the
last copy of each descriptor is closed, so a starter that keeps its own
copies open keeps the pads alive. The order for a starter is: write `off`,
wait for the `mode` line, send `SIGTERM`, and close its copies of the pool
right after the `exec` in any case.

`padsim` has one loop and, while the kernel removes a device, one helper
thread per device being removed. The helpers do nothing but that one
request; every other write and every log line comes from the loop.

uhid devices are created with `UHID_CREATE2` only. The older create request
checks that the writer has the opener's credentials and fails with `EACCES`
after the drop. Input goes out as `UHID_INPUT2`. A test searches the sources
for the older request names, and the dumps for their numbers.

uinput devices are set up with the one-write `struct uinput_user_dev` and
`UI_DEV_CREATE`, which is all that uinput version 4 of Linux 4.4 has. This
form cannot carry an axis resolution. Force feedback is never declared.

`--dir DIR` names the directory of the two steering files (default
`/data/local/tmp/apptest`). The directory must be writable by UID 2000.

`--test-descriptors` skips every `ioctl`. The tests use it to run the real
loop against socket pairs. With it, `--test-removal-ms N` makes every
removal take N ms longer, as a kernel does. Neither is of use against a
kernel.

### What the kernel asks

MEASURED under qemu with the 4.4 kernel and `CONFIG_HID_SONY=y`
(`qemu/expected/sony.txt`, `generic.txt`), except the last two rows of the
first column, which no driver of that kernel asks and a raw reader did.

| Device | Request | Answer |
|---|---|---|
| `ds4-bt`, `ds4v2-bt` under hid-sony | `GET_REPORT` feature 0x05 (calibration), once. READ: up to three times until the checksum fits | 41 bytes, CRC-32 with seed 0xa3; from the next report on `padsim` sends 0x11 |
| `ds4-usb` under hid-sony | `GET_REPORT` feature 0x81 (address), then 0x02 (calibration) | 7 bytes with the address `02:50:53:49:4d:0<slot>`, last octet first; 37 bytes |
| either DualShock 4 | output report for the light bar: `UHID_OUTPUT` 0x11 (78 bytes, CRC seed 0xa2) or 0x05 (32 bytes) | logged, with `crc=ok` or `crc=bad` |
| `ds4-bt`, `ds4v2-bt` | feature 0x02 through hidraw | 37 bytes: the USB calibration table without a checksum. It switches the pad to 0x11 like 0x05 does. What a real pad answers to 0x02 on Bluetooth is in no source read; the size is the one its descriptor declares |
| any | feature 0xa3 (DualShock 4), 0x09, 0x20 (DualSense): only a newer driver or hidraw asks | answered from tables; the text fields say `padsim` |
| any | a report id without a table | `err` = `EIO` in the same loop pass; the kernel would otherwise wait five seconds |

A request that arrives while its pad is being removed is not answered and
is logged as `request-dropped`; the kernel ends it itself when the device
is gone.

hid-sony reads the Bluetooth address from the `uniq` string and refuses a
second pad with the same address, so each slot has its own. The calibration
answers are nominal: gyro references of 8640 at 540 degrees per second and
accelerometer references of 8192 make the 4.4 driver's arithmetic come out
at exactly 64 times the raw gyro value and 1 times the raw accelerometer
value. A zero there would be a division by zero in the driver; a unit test
checks the fields the way the driver reads them, in both field orders.

## Steering

`padsim` reads one file and writes one file in its directory. Both rules are
those of the design this package implements.

`pad-mode` is polled every 50 ms by device, inode, modification time and
size. It holds one line of at most 127 bytes from the characters `[a-z0-9:,.= -]`:
`off`, or one to four pads separated by spaces, each
`<device>[:<timeline>[:<option>,...]]`. The first pad is slot 0. A new
inode restarts every timeline at zero, also when the text is the same. A
missing, empty or malformed file means `off`, and the log gets one
`bad-mode` line with the reason (`missing`, `unreadable`, `empty`,
`too-long`, `character`, `device`, `timeline`, `option`, `hz`, `too-many`,
`pool`).

Write it beside and rename it over, so that `padsim` never reads half a
line. A file rewritten in place can be read while it is empty or half
written: that gives a `bad-mode` line and `off`, and then the mode once the
text is complete, so the pads are removed and created once more than
intended. On the lab guest only `toybox` has the applets:

```
echo 'dualsense-bt:full' > /data/local/tmp/apptest/pad-mode.new \
  && /system/bin/toybox chmod 644 /data/local/tmp/apptest/pad-mode.new \
  && /system/bin/toybox mv -f /data/local/tmp/apptest/pad-mode.new /data/local/tmp/apptest/pad-mode
/system/bin/toybox cat /data/local/tmp/apptest/pad-log
```

Timelines: `full` (default), `axes`, `hold`, `replug`, `loop`. Options:

| Option | Effect |
|---|---|
| `sys` | the buttons phase also presses the system button (PS, Xbox, Steam). Off by default: Android acts on it |
| `click` | the buttons phase also presses the touchpad click (both pad clicks on the Steam Controller). Off by default: under hid-sony the DualShock 4 touchpad is a mouse and the click is a mouse click |
| `realname` | the device name has no ` (sim)` suffix |
| `hz=<n>` | reports per second, 1 to 1000, default 250 |

`pad-log` is truncated when a mode is read and stops at 256 KiB with a
`log-full` line. Each line is `<ms> <slot> <device> <event> <fields>`.
`<ms>` counts from the `mode` line; lines that belong to no pad have `- -`
for slot and device. `pad-log` must be a regular file or absent. Anything
else there (a FIFO, a device) is not opened for writing: `padsim` says so
on standard error once per mode and plays without a log.

### What a mode change does, and when

1. `padsim` sees the new file at most 50 ms after the rename.
2. It asks the kernel to remove every pad of the old mode, all at once,
   and waits until the kernel has finished. Their last events (`close`,
   `stop`, `removed`) go to the old log, under their own names.
3. Only then it truncates `pad-log` and writes the `mode` line. Whoever
   reads a new `mode` line therefore finds no node of the old mode.
4. Timeline time 0 is `settle` ms after the `mode` line: 200 if step 2
   removed a pad, less if the last removal was a while ago, 0 if there was
   none.

So timeline time 0 is 0 to 50 ms, plus the kernel's removal time, plus
`settle` after the rename, and a harness cannot know it from its own clock.
It should wait for the `mode` line, take all times from `pad-log`, and
keep its own actions 100 ms away from timeline instants. The `mode` line
repeats the text of the file and has no counter, so the line of a mode
that replaces one with the same text looks like the old one. A harness
that needs to tell them apart goes through `off` in between and waits for
`line=off`. MEASURED under
qemu on one emulated processor, three or four runs: the kernel removes a
hid-generic pad in 50 to 58 ms, a hid-sony pad in 138 to 199 ms, the Steam
clone in 83 to 90 ms, and it removes several pads one after another also
when they are asked for together: four uhid pads with eight nodes were
gone 813 to 881 ms after the rename of `off`, a DualShock 4 with both
clones (six nodes) after 463 to 525 ms, and a pad that replaced another
had its node 272 to 347 ms after the rename. These are not the headset's
times.

While the kernel removes one pad, the other pads keep their pace (MEASURED
under qemu: beside a DualShock 4 being removed, no step of an Xbox pad's
stick circle came more than 51 ms after the one before, where a step that
the kernel's fuzz filter drops already makes 47 ms; before, the circle
stood still for 270 ms). A pad that is
due back while its own removal is still under way waits for it and for the
200 ms, and the log has `defer connect`.

If `padsim` is not scheduled for a while (a stopped process, a stalled
guest), it sends the reports it missed in one burst when it runs again, each
with the bytes its time slot would have had, so the bytes of a run still
equal those of a dump. A pad that was 100 ms or more behind gets one `late
ms=<n>` line per burst. A record with a `late` line in it has input that
did not arrive at its timeline time.

| Event | Meaning |
|---|---|
| `mode settle=<ms> line=<text>` | a mode was read. Timeline time 0 is `settle` ms later: `padsim` keeps 200 ms between a destroy and the next create |
| `bad-mode reason=<r>` | the mode was refused; nothing plays |
| `connect id=<vid>:<pid> bus=<n> version=<v> name=<name>` | device created |
| `disconnect` | the kernel was asked to remove the device. No report is sent from here on |
| `removed took=<ms>` | the kernel has removed it, that long after `disconnect`: its nodes are gone. For the pads that a mode change removes, the line is the last of the old log, which is truncated right after; the new `mode` line stands for it |
| `defer connect` | a create waited for a removal or for the 200 ms rule |
| `late ms=<n>` | the loop was that far behind this pad's timeline and has caught up in a burst |
| `request-dropped type=<n>` | the kernel asked for a report (uhid event 9 or 13) while the pad was being removed; not answered |
| `exit signal=<n>` | `padsim` was told to stop, has removed its pads and exits |
| `mark <phase>` | the timeline entered a phase |
| `press <button>` | the buttons phase pressed it. `skipped=no-field report=<id>` means the report in use has no bit for it, so nothing was sent |
| `switch report=<id> size=<n> after=<id>` | a Bluetooth pad changed to its long report after that feature request |
| `get-report id=<id> type=<t> reply=<n or error>` | the kernel asked for a report |
| `set-report id=<id> type=<t> size=<n> known=<0 or 1> hex=<bytes>`, `output id=<id> size=<n> via=<output or set-report> known=<0 or 1> [crc=...] <named bytes> hex=<all bytes>` | the kernel sent a report to the pad: rumble, lights, trigger effects |
| `start flags=<n>`, `open`, `close`, `stop`, `event type=<n>` | uhid life cycle: a driver bound, something opened the device; and any other event the kernel sends |
| `touch <n> [id=<id>] x=<raw> y=<raw>`, `gyro x= y= z=`, `accel x= y= z=` | once per phase, 250 ms in: the values as sent, read back from the report bytes. They are the record for data no generic driver decodes |
| `touch unsent ...`, `motion unsent ...` | the report in use cannot carry them |
| `error <what>=<errno>` | a write failed; that pad stops until the next mode. `error read=0`: the descriptor reported end of file, which a uhid descriptor never does. `error disconnect=<errno>`: the kernel refused the removal |

Input reports are not logged: at 250 a second they would fill the log in a
minute. `--dump` shows them.

## Timelines

All times are milliseconds of timeline time. Values come from integer
arithmetic over a 65-entry sine table; there is no random number and no
clock in them.

`full` (20 s):

| Time | Phase | Content |
|---|---|---|
| 0 | | connect |
| 0 to 1000 | `idle` | at rest: 1 g on the Y axis, no rotation, counters and sensor clock running |
| 1000 to 1200 | `gesture` | south button down for 100 ms. A browser shows a pad to a page only after a button press |
| 1200 to 4200 | `stick-left`, `stick-right` | one full circle each, 64 steps in 1500 ms, clockwise from up |
| 4200 to 5800 | `dpad` | eight positions, 200 ms each, clockwise from up |
| 5800 to 7800 | `trigger-left`, `trigger-right` | 0 to full to 0 in 1000 ms each; the digital trigger bit follows the analog value where the pad has one |
| 7800 to 11000 | `buttons` | one button per 200 ms, 150 ms down: east, west, north, L1, R1, L3, R3, select, start; then what the pad has of Share, mute, Edge Fn and paddles, Steam grips and quick access; then `sys` and `click` if asked |
| 11000 to 12000 | `touch1` | one finger from (10 %, 50 %) to (90 %, 50 %) to (90 %, 10 %); it lifts 40 ms before the end |
| 12000 to 13000 | `touch2` | two fingers apart from the centre and back, then both lift. On the Steam Controller the two contacts are the two pads |
| 13000 to 16000 | `yaw`, `pitch`, `roll` | one sine period of angular rate each, peak 90 degrees per second; gravity turns with the pad (28.6 degrees at most) |
| 16000 to 17000 | `idle` | |
| 17000 | | disconnect |
| 19000 | | connect |
| 19200 to 19400 | `gesture` | |
| from 19400 | `idle` | held at rest, reports continuing |

`loop` is `full`, then again and again from 1200 (each pass disconnects and
reconnects). `axes` (6 s) is the session-safe one: right stick circle 1000
to 2500, triggers 2500 to 4500, disconnect at 5000; no button press, no left
stick, no d-pad. The digital trigger bits (L2 and R2 of the PlayStation
pads and the Steam clone) stay off in `axes` while the analog values ramp,
so that no key event at all comes from it (MEASURED under qemu for
`ds4-bt:axes` under hid-sony, which has keys for those bits, and for
`xbox-bt:axes`; a test decodes every report of every device for it). A real
pad sets those bits; `full` does too. `hold` connects, presses south once at 1000 and rests.
`replug` connects for two seconds and disconnects for two, forever, with the
south press one second after each connect.

## Devices

Names are the real product names plus ` (sim)`. `phys` is
`pacific-padsim/<slot>`. Bluetooth devices carry `uniq`
`02:50:53:49:4d:0<slot>`. Android and Chromium choose layouts and mappings
by vendor and product, so a simulated pad is treated as the real model.

To recognise a simulated node, match `phys` against `pacific-padsim/` and
the ids. MEASURED under qemu (`qemu/expected/`):

- `phys` is on every node of both routes.
- The name does not always end in ` (sim)`: hid-sony appends its own suffix
  after it (`Wireless Controller (sim) Touchpad`, `Wireless Controller
  (sim) Motion Sensors`). The Steam clone's second node is `Steam
  Controller Motion Sensors (sim)`.
- A uhid pad sits at
  `/sys/devices/virtual/misc/uhid/<bus>:<vid>:<pid>.<n>/input/inputN`; a
  clone has no parent device, `/sys/devices/virtual/input/inputN`.
- The lab kernel has input devices of its own: `event0` is `hbtp_vm`, and
  `mice` and `mouse0` exist, so the first simulated node is `event1`. A
  reconnected pad got the same event numbers again with a new `inputN`, so
  a mirror must key on `inputN` or on `phys`, not on the event number.
- The three nodes of a hid-sony pad appear within 1 ms and go one after
  another, the last 81 to 130 ms after the first when the pad goes alone.

| Name in `pad-mode` | Ids, bus | Route | Reports sent |
|---|---|---|---|
| `ds4-bt`, `ds4v2-bt` | 054c:05c4, 054c:09cc, Bluetooth, version 0x0000 | uhid | 0x01 (10 bytes) until a `GET_REPORT` of feature 0x02 or 0x05, then 0x11 (78 bytes, CRC seed 0xa1) with sensors and touch |
| `ds4-usb` | 054c:05c4, USB, version 0x0100 | uhid | 0x01 (64 bytes) with sensors and touch |
| `dualsense-bt`, `edge-bt` | 054c:0ce6, 054c:0df2, Bluetooth | uhid | 0x01 (10 bytes) until a `GET_REPORT` of feature 0x05, then 0x31 (78 bytes, CRC) with sensors, touch, mute, and the Edge's four extra buttons |
| `dualsense-usb` | 054c:0ce6, USB | uhid | 0x01 (64 bytes) with sensors and touch |
| `xbox-bt` | 045e:0b13, Bluetooth | uhid | 0x01 (17 bytes) |
| `xboxone-bt` | 045e:02fd, Bluetooth | uhid | 0x01 (17 bytes); with `sys` the Xbox button in report 0x02 |
| `xbox-usb` | 045e:0b12, USB | uinput | the input device the xpad driver registers for a Series pad |
| `steam-usb` | 28de:1302, USB | uinput, two nodes | the two input devices the upstream hid-steam driver registers: the pad and "Motion Sensors" |

The two uinput rows are clones of a driver's view. The Xbox USB protocol is
not HID, and no HID descriptor of the 2026 Steam Controller is published in
any source read, so their wire formats are not simulated and no kernel
driver is exercised by them.

Not built: `steam-hid`, `sense-l` and `sense-r` (the Steam Controller and
the PS VR2 Sense as HID devices). Each needs a report descriptor: one
capture from the real device, or a self-written vendor-page descriptor
together with a driver that parses the raw reports. `ds4v2-usb` and
`edge-usb` need only a row in `devices.c` and a line in the lock file (the
CTS has both register files).

### What each presents: the 4.4 kernel of this project and a recent kernel

The middle column is MEASURED under qemu (`qemu/README.md`, "What the
kernel did"), and for the two clones and the hid-generic rows that holds
for the first column too, whose kernel differs only in `CONFIG_HID_SONY`.
The project's configuration generator has set that option since; a lab
kernel built before that is the first column.
The rest is READ from the kernel sources named in `devices/*.h` and the
project's devices report.

| Device | Linux 4.4 as configured for the headset | Linux 4.4 with `CONFIG_HID_SONY=y` | Recent kernel (v7.4) |
|---|---|---|---|
| `ds4-bt`, `ds4v2-bt`, `ds4-usb` | no driver binds: the ids are reserved for hid-sony, which is not built. No input device | the backported hid-sony binds. Three input devices: pad (sticks, triggers, hat, 13 buttons), "Motion Sensors" (`INPUT_PROP_ACCELEROMETER`, accelerometer and gyro axes, `MSC_TIMESTAMP`), "Touchpad" (two slots, 1920 by 942). Version becomes 0x8000 or 0x8100. It asks for calibration, which switches the Bluetooth pad to 0x11. Rumble only with `CONFIG_SONY_FF` | hid-playstation binds: the same three devices |
| `dualsense-bt`, `edge-bt` | hid-generic binds. One input device from report 0x01: sticks, triggers, hat, 14 buttons. Nothing asks for feature 0x05, so the pad stays on the short report and sends no touch or motion, as a real one would | the same | hid-playstation asks for calibration; the pad switches to 0x31; three input devices; the Edge adds four buttons |
| `dualsense-usb` | hid-generic: sticks, triggers, hat, 15 buttons (with mute). Touch and motion are in the vendor-defined part of the report: sent, visible on hidraw only | the same | hid-playstation: three input devices |
| `xbox-bt`, `xboxone-bt` | hid-generic: sticks, triggers as `ABS_BRAKE` and `ABS_GAS`, hat, buttons, `KEY_RECORD` (0b13) or `KEY_BACK` (02fd). No rumble | the same | hid-microsoft adds rumble |
| `xbox-usb` | the clone: a uinput device with the keys and axes of xpad. A real pad would get nothing on this kernel (xpad is not built and its table lacks 0b12) | the same | a real pad gets this device from xpad, with rumble |
| `steam-usb` | the clone: two uinput devices. A real pad would be a mouse and keyboard only (hid-steam of 4.4 does not know it) | the same | a real pad gets these two devices from hid-steam (v7.3 and later), with axis resolutions, which the clone lacks |

Which request a real Bluetooth DualShock 4 honours for the switch to 0x11
is not established: the 4.4 driver asks 0x05 on Bluetooth, the design names
0x02 and 0x05, and `padsim` answers both and switches on either.

A DualSense on Bluetooth that a raw reader has asked for feature 0x05 sends
report 0x31 only. hid-generic decodes nothing of it, so from then on the
pad's input device is silent on the 4.4 kernel until the pad reconnects
(MEASURED under qemu, `generic`: the request at 500 ms, no key event for the
gesture at 1000 ms). A real pad does the same; a page that uses WebHID on
it takes it away from the Gamepad API there.

hid-generic gives the Xbox Bluetooth sticks fuzz 255 and flat 4095 and the
triggers fuzz 3 and flat 63, and the Steam clone asks for fuzz 256 on its
pads and 128 on its accelerometer, as the driver it copies does. The kernel filters such an axis:
MEASURED a full stick circle reads 197 to 65338 of 0 to 65535, and a lifted
Steam pad that writes 0 stays at a remainder below the fuzz. Axes without
fuzz read exactly. A comparison of evdev or Gamepad API values with the
timeline must allow the fuzz on these axes.

### Simulated but not readable by a page

A page reads a game controller through the Gamepad API: buttons and axes,
`mapping`, and connect and disconnect events, on a visible page. `padsim`
sends more than that. What a page cannot read, and why:

| Sent by `padsim` | Why a page does not see it | What would make it readable |
|---|---|---|
| touch contacts (DualShock 4, DualSense) | the Gamepad API has no touch surface. Under hid-sony Android turns the DualShock 4 touchpad into a mouse pointer, so a page sees pointer movement, not contacts. On the DualSense paths of 4.4 nothing decodes the bytes | WebHID over hidraw, or the experimental touch extension of the Gamepad API |
| gyro and accelerometer | no web API carries a controller's motion sensors. Under hid-sony Android has two sensors on the device, which deliver nothing until a listener asks ([Pad Check](../padcheck/MainActivity.java) does). DualSense: not decoded on 4.4 | WebHID over hidraw, or an experimental sensor extension |
| the long reports 0x11 and 0x31 as a whole | vendor-defined: hid-generic maps none of it | a driver (hid-sony, hid-playstation) or hidraw |
| mute, Edge Fn and paddles | only in the long DualSense reports, which nothing decodes on 4.4 | hid-playstation in the kernel, then Android key layouts |
| DualSense touchpad click | arrives in Android as `BUTTON_1`, which is outside the 17 buttons Chromium's standard mapping exposes | a mapping change in the browser |
| Steam bottom grips, quick access, pad presses | Chromium exposes two extra buttons beyond the standard set (`BUTTON_C`, `BUTTON_Z`: the top grips); the others stay in Android | a Steam mapping in the browser |
| Steam motion sensors | as above; and the clone has no axis resolution, so Android's scale for them is wrong (it divides by the resolution) | the real driver, or newer uinput setup calls on a newer kernel |
| output reports (rumble, light bar, trigger effects) | they travel from the host to the pad. `padsim` decodes and logs them. On 4.4 as configured nothing produces them. With `CONFIG_HID_SONY=y` the driver sends the light bar report; rumble also needs `CONFIG_SONY_FF`. No web API reaches the light bar or the trigger effects | `CONFIG_SONY_FF` for rumble; WebHID for the rest |
| everything, inside an immersive session | the design this package implements concludes (from source reading, not from a run) that an unpatched browser stops consuming the pad when a page enters a session, and that Android then turns the unconsumed controller keys into fallback keys: Back, a d-pad centre press, Menu, Home. Hence `axes`, which presses nothing | the browser change that keeps gamepads live in a session |

## Key layouts and key character maps

[keylayout/](keylayout) has one layout under four names,
`Vendor_28de_Product_1302.kl` to `1305`, for the four Steam Controller ids.
Android's `Generic.kl` does not fit the hid-steam interface: it reads the
left pad as a hat and has no line for the d-pad keys, the grips or the
trigger axes. The lab loader installs the files into
`/data/system/devices/keylayout/`.

[keychars/](keychars) has one key character map under the name of each
simulated id. It lists the controller keys with no behaviour, so Android
has no fallback key for them (READ AOSP android-14.0.0_r50
`libs/input/KeyCharacterMap.cpp:241-262`: a fallback is produced only from a
`fallback` entry). This is the lab option "nofallback" for pressing buttons
inside a session of an unpatched browser. It is installed only on request,
into `/data/system/devices/keychars/`, and it also applies to real pads with
those ids on that image. That it has the intended effect is INFERRED; it has
not been loaded by Android. It does not stop the arrow keys Android makes
from a stick or hat.

## `--dump`

`--dump 'MODE LINE'` plays the mode against a virtual clock and prints what
it would do, without descriptors, without privileges and without waiting:

```
L <pad-log line>
W <ms> <slot> <uhid|uinput0|uinput1> <hex of the bytes written>
I <ms> <slot> <uinput0|uinput1> <ioctl name> <argument>
R <ms> <slot> uhid get-report <id>
```

`W` lines are the exact bytes of each `write`: a `struct uhid_event` cut
after its last used byte (the kernel zero-extends a short write), a
`struct uinput_user_dev` (1116 bytes), or `struct input_event` records (24
bytes each on a 64-bit kernel, time fields zero). `--get 0x05` pretends the
kernel asked for those feature reports right after each connect (`R`
lines), which is how the long Bluetooth reports are reached in a dump.
`--ms N` ends the dump after N ms; the default is the timeline's length
plus 500 ms. The dump ends by destroying every device.

Two dumps of the same mode are equal byte for byte, and the arm64 binary
under `qemu-aarch64` prints the same as the host binary (both tested).

## Tests

`build.sh` runs them; all were run on this machine as root and, for
`test/run.py`, also as an unprivileged user. The kernel round trip is not
part of `build.sh`; [qemu/README.md](qemu/README.md) says how it is run and
what it showed.

- [test/test.c](test/test.c): CRC-32 check value; bit packing; the sine
  table against libm; every layout for fields that overlap, leave the report
  or touch the checksum; every layout packed for 46 states against a second
  statement of the scaling; known bytes from the CTS files; the calibration
  answers read as the 4.4 hid-sony and hid-playstation read them; the
  timelines at fixed times and over every millisecond of the buttons phase;
  the mode parser; the clone tables.
- [test/hidwalk.py](test/hidwalk.py) is a HID report descriptor walker
  written from the HID specification, apart from the C packer.
  [test/run.py](test/run.py) uses it to decode every short report of every
  uhid device over the `full` timeline from the CTS descriptor alone, and
  checks report sizes, rest values, the stick circles, the hat order, the
  trigger ramps and each `press` log line against the decoded button usage.
- The long reports are vendor-defined, so the walker gives only their size.
  `run.py` reads them by offsets written down a second time from the kernel
  sources: counters, sensor clock, gyro and accelerometer values, touch
  contacts, battery byte, and the checksum against `zlib.crc32` with the
  seed byte.
- 176 reports of the CTS test files (buttons, d-pad, sticks, triggers, the
  Xbox One S system report) are compared with what `padsim` sends for the
  same action, outside counters. Two known differences are allowed for and
  stated in the test: the synthetic CTS reports rest the DualSense hat at 15
  and the sticks at 0x7f, where the captured ones and `padsim` use 8 and
  0x80; and they move a trigger without its digital bit.
- Feature answers: size against the descriptor and against the CTS answer
  for the same id; checksum; the address.
- The clones: setup structure, declarations, key and axis events against
  the `press` lines and against the Steam key layout file.
- Determinism, as above.
- A live test starts the real loop with socket pairs in place of the
  kernel: the start line and the identity after the drop (UID, GID, no
  groups, no capabilities, `no_new_privs`), the descriptors it holds, the
  calibration exchange and the switch to 0x11, an unknown id, output
  reports both ways and with no bytes, 250 reports a second, the mode file
  rules (rename with the same text, rewrite in place, malformed, pool,
  `off`, missing), the 200 ms rule, and the log cap.
- Removal, with `--test-removal-ms` standing in for the kernel's delay: a
  second pad keeps its pace while the first is removed for 600 ms; the
  removed pad's last events are logged under its name and a request to it
  is dropped; a mode change removes two pads at the same time, starts the
  new log only afterwards and creates 200 ms after the last removal; a pad
  due back during its own removal waits; `SIGTERM` removes the pads, logs
  and exits with status 0.
- Faults: a FIFO in place of `pad-log`, with and without a reader; a
  stopped process (`late`); a descriptor at end of file (`error read=0`,
  and no processor time burnt afterwards).
- Each of these fixes was taken out again in a copy of the sources, one at
  a time (21 changes), and each time the test named for it failed. The
  three live tests also passed with the loop built with
  `-fsanitize=thread` and with `-fsanitize=address,undefined`, without a
  report from either.
- [Pad Check](../padcheck/MainActivity.java): one test reads its source for
  the order of two statements (a device is accepted before its kind is
  stored). Nothing else of it is tested here.

## Not run anywhere

- Nothing has run on the headset or under Android: the key layouts and key
  character maps have not been parsed by Android, and no page has seen a
  simulated pad. The kernel round trip in [qemu/](qemu) is the headset's
  kernel tree on one emulated processor; its times are not the headset's.
- hid-playstation, hid-microsoft, xpad and hid-steam (the "recent kernel"
  column above) were not run. Neither was the `loop` timeline or `hz=`
  against a kernel.
- A pad whose removal the kernel never finishes. `padsim` then waits: a
  mode change and a stop both wait for every removal, without a time limit.
  The other pads of the current mode keep playing meanwhile, but no new mode
  is read.
- `SIGKILL`, and a starter that keeps copies of the pool descriptors, on a
  kernel: that the devices stay until the last copy closes is READ from the
  uhid and uinput release functions, not run.
- The device names of the uhid rows are from memory of real pads, not from a
  source read for this package. Nothing in Android or Chromium keys on them.
- The Steam clone's pad and accelerometer orientation and its sensor clock
  unit are assumptions (the driver passes the device's values through and
  does not say); `devices/steam.h` states them.
- The trigger-effect bytes named in the DualSense output log were not
  re-read from their source for this package; the rest of that report was.
- The drop to UID 2000 by `padsim` itself and by its starter, and
  `PR_SET_NO_NEW_PRIVS`, were run on this machine's kernel (6.18) and on
  4.4 under qemu; SELinux was in neither.
- [Pad Check](../padcheck/MainActivity.java) was extended to ask for the
  sensors of these controllers and to keep the lowest and highest value per
  axis. It builds; it has not been installed or started.

## Sources and licences

This package is MIT, like the repository. The report layouts in
[devices/](devices) are facts restated in own tables; each file names the
source files, versions and lines it was checked against. No structure,
macro name or comment was copied from the kernel or from any other source.

The HID report descriptors are those of the Android Compatibility Test
Suite, Copyright The Android Open Source Project, licensed under the Apache
License 2.0 (`platform/cts`, tag `android-14.0.0_r50`,
`tests/tests/hardware/res/raw/`). They are fetched at build time by hash and
compiled into the binaries; they are not in this repository. A binary built
here therefore contains Apache-2.0 material and should be passed on with
this notice. The feature answers (calibration, firmware, address) are own
tables, not the CTS ones.
