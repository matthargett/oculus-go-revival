# padsim against the 4.4 kernel, under qemu

`padsim` writes to `/dev/uhid` and `/dev/uinput`. This directory boots the
headset's own 4.4.302 kernel tree in an emulated arm64 machine, gives
`padsim` those two devices the way the lab loader will, and records what
the kernel made of every simulated pad: which driver bound, which input
devices appeared, what a reader of evdev and of hidraw saw. No headset is
involved and nothing here runs Android.

Claims are marked MEASURED (a line of `expected/` or of the raw console
log), READ (a source line) or INFERRED.

## Files

| File | What it is |
|---|---|
| `kernel.config` | the options laid over `pacific_defconfig`: seven for the emulated machine, and `HID_SONY`, `UHID`, `INPUT_UINPUT`, `HIDRAW`, `INPUT_EVDEV` |
| `init.c` | process 1 of the initramfs. There is no shell in it; `init` reads one of the step files |
| `steps/*.txt` | the four scenarios: `sony`, `generic`, `clones`, `plug` |
| `evread.c` | watches `/dev/input`, prints every node's name, ids, `phys`, driver, key and axis bits, and every event |
| `check.py` | reads a console log, checks it against the timeline, prints a transcript without run-to-run noise |
| `expected/*.txt` | the transcripts of the run described below |
| `run.sh` | kernel build, initramfs, four boots, checks, comparison with `expected/` |

## Running it

    ../build.sh                       # builds ../build/padsim (arm64, static)
    PATH=<llvm>/bin:$PATH ./run.sh <kernel tree>

`run.sh` prints one line per scenario and exits 0 when every check passed
and every transcript equals `expected/`. The raw console logs stay in
`build/raw-<scenario>.log`. `UPDATE=1` rewrites `expected/`.

## How a boot goes

`init` mounts devtmpfs, proc and sysfs, starts `evread`, and then follows
the step file named on the kernel command line (`steps=sony`).

- `pool U I`: as root it creates a node from the device numbers in
  `/sys/class/misc/{uhid,uinput}/dev`, opens it U and I times, and removes
  it. It removes `/dev/uhid` and `/dev/uinput` too, so that every device
  below can only have come from a descriptor opened here.
- `padsim dropped`: the child clears its groups, sets GID and UID 2000 and
  `no_new_privs`, and only then executes `padsim --uhid … --uinput …`.
  This is the split of design 2.3. `padsim self` leaves the drop to
  `padsim` (it is started as root and drops by itself).
- `mode <line>` replaces `pad-mode` by rename, `log` prints `pad-log`,
  `events` prints what `evread` saw, the `hidraw-*` steps read and write
  the hidraw node of a slot, `at <ms>` waits for a time after the last
  mode.
- `signal <n>` sends `padsim` a signal and waits up to three seconds for it
  to end. `init` keeps its own copies of the pool descriptors open the
  whole time, so a pad that `padsim` does not remove itself stays.

The kernel of this tree does not bind its PL011 driver on qemu's `virt`
board (MEASURED `of_amba_device_create(): amba_device_add() failed (-517)
for /pl011@9000000`, `Warning: unable to open an initial console.`), so
there is no `/dev/console`. Every program writes records to `/dev/kmsg`
and the early console prints the kernel log. `@#` is a step, `@|` its
result, `@L` a line of `pad-log`, `@V` a line of `evread`.

The lab configuration also warns twice while it boots on this machine,
in `socinfo_init` and `msm_sd_register` (MEASURED, before `init` starts):
Qualcomm platform code without its hardware. `check.py` looks for faults
and HID errors from the first step on and found none.

## What was run

On 2026-12-29, x86-64 Linux host, qemu-system-aarch64 8.2.2 (TCG), kernel
`4.4.302-pacific+` built by `platform/pacific/linux44/make.sh` with clang
23.1.8 (`Image`, no modules, 4 min 12 s on four cores), `padsim` with
SHA-256 `1c013ae0…b1ea72f76`, `init` and `evread` built with
aarch64-linux-gnu-gcc. Run again the same day with the player as
committed (SHA-256 `3b8734db…c51b0436`, NDK r28c) and a kernel built
fresh: the same four counts of checks, and `run.sh` exits 0.

The four boots take about three minutes together. With the step files as
they are here, `run.sh` ran four times from the kernel tree path: once to
write `expected/` and three times against it, each with exit status 0 and
no difference. The checks passed: 182 in `sony`, 200 in `generic`, 241 in
`clones`, 72 in `plug`. One wording in `check.py` was changed after the
third run; `expected/` was then written again by `check.py` from the
console logs of the first, the logs of the second and third gave the same
four files, and the fourth run was made with the files as they are.

Two runs show that the checks can fail:

- `check.py` with its stick circle mirrored, over the same logs: 22 checks
  fail.
- The `padsim` that was reviewed before this one (SHA-256
  `1814330f…c2915fe1`), same kernel, same steps: `run.sh` exits 1 with six
  failed checks: finding 2 below twice, findings 7, 11 and 12 once each,
  and one that follows from 12 (`every pad node was removed again`).
  Finding 1 shows as another line of the transcript, not as a check.

Seven earlier runs led to the first step files. Three of them gave another
transcript or a failed check without a change that explained it, and each
time a step sat on an edge:

- A log was read, or a feature report asked for, 1500 ms after the mode
  was written. `padsim` writes two lines 1450 ms into its timeline,
  which starts up to 50 ms after the write (finding 10), so the lines
  were there in one boot and not in the next. These steps are now at
  1350 or 1700 ms.
- A DualShock 4 was held beside an Xbox pad that left at 5000 ms, where
  the DualShock 4 presses its gesture. With the `padsim` of that time the
  removal held the player and the press lasted 118 ms, not 100 (finding
  2). That scenario is back in `clones` and the press now lasts 100 ms.

An idle guest follows the host's clock even with instruction counting,
so two boots agree to a few milliseconds, not exactly. A transcript
therefore keeps the times of `pad-log` lines that the timeline writes,
rounded down to 50 ms, and replaces the times of lines that answer the
kernel by `*`. It leaves out HID instance numbers, input and hidraw
numbers, removal times, the bytes of reports read from hidraw (they carry
counters) and the events themselves; the checks speak for those. Where
several pads are up, the log and the nodes are listed by slot. `init` and
`evread` are compiled on the host that runs this, so another compiler
gives another initramfs and may move a kernel-timed line across an edge
not found yet; the `ok` and `FAIL` lines are what matters then.

`CONFIG_HID_SONY` is the only option of the five under test that the lab
configuration lacked (MEASURED by `diff` of the two resolved
configurations). `CONFIG_SONY_FF` stays off, so the driver registers no
force feedback.

## What the kernel did

| Mode | Driver | Input devices | Notes |
|---|---|---|---|
| `ds4-bt`, `ds4v2-bt` | `sony` | `… (sim) Touchpad`, `… (sim) Motion Sensors`, `… (sim)`; version 0x8000 | asks feature 0x05 once, gets 41 bytes, raises no checksum complaint; the pad switches to report 0x11; the driver sends its light bar report through `UHID_OUTPUT`; four LEDs and a battery (90 %, Discharging) |
| `ds4-usb` | `sony` | the same three; version 0x8100 | asks 0x81 then 0x02; battery 80 %, Charging |
| `ds4-bt:axes` | `sony` | the same three | both trigger axes ramp and no key event comes: the digital trigger bits, which this driver reports as `BTN_TL2` and `BTN_TR2`, stay off in this timeline |
| `dualsense-bt`, `edge-bt` | `hid-generic` | one: 14 keys, six axes, hat | `mute` and the four Edge buttons are not in the report this driver reads |
| `dualsense-usb` | `hid-generic` | one: 15 keys | touch and motion reach hidraw only |
| `xbox-bt` | `hid-generic` | one: sticks `ABS_X/Y/Z/RZ`, triggers `ABS_BRAKE/GAS`, hat, `KEY_RECORD` | |
| `xboxone-bt` | `hid-generic` | the same with `KEY_BACK` and `KEY_HOMEPAGE` | |
| `xbox-usb` | none (uinput) | one, 045e:0b12, version 0x0500 | sysfs path `/devices/virtual/input/inputN` |
| `steam-usb` | none (uinput) | `Steam Controller (sim)`, `Steam Controller Motion Sensors (sim)`; the kernel accepted key codes 0x220 to 0x227 and `MSC_TIMESTAMP` | |

For each of these the `full` timeline was read back from evdev: both
stick circles, both trigger ramps, the eight d-pad positions, every
button in the order of the `press` lines of `pad-log`, and for the
DualShock 4 and the Steam clone the touch contacts and the three motion
phases. Each event was compared with the timeline value at its time,
within 12 ms and within one unit plus the axis's fuzz. The hid-sony
gyro reads 64 times the raw value and the accelerometer the raw value,
as `padsim`'s calibration table intends (MEASURED peak 92096 = 1439 × 64;
8192 at rest).

Connect, disconnect and reconnect on inherited descriptors, UID 2000, no
groups, no capabilities: `full` reconnects every pad once; `plug` gives
`padsim` one uhid and two uinput descriptors and replugs a DualShock 4
three times, an Xbox pad twice and the Steam clone twice on them, then
changes pad type on the same descriptor 300 ms apart, then asks for more
pads than the pool has and gets `bad-mode reason=pool`.

hidraw: an output report written by a raw writer arrives in `pad-log`
(`output id=0x11 size=78 via=output known=1 crc=ok … weak=40 strong=80
red=10 green=20 blue=30`; the same for 0x05 on USB, 0x03 on Xbox, 0x31 and
0x02 on DualSense). A feature request with a table is answered in the
same millisecond; one without is refused in the same millisecond with
`EIO`. A DualSense on Bluetooth sends the 10-byte report until a raw
reader asks for feature 0x05, and 78-byte reports 0x31 after it. Asked at
500 ms, before the gesture, the pad's input device stays silent from then
on: no key event for the press at 1000 ms and no event of any kind after
900 ms (`generic`, second `dualsense-bt:hold`).

Stop: `SIGTERM` while a DualShock 4 and the Steam clone are up. `padsim`
ended with status 0 after 236 to 245 ms, its log ends with the two
`removed` lines and `exit signal=15`, and `/dev/input` holds `event0`,
`mice` and `mouse0` again, although `init` still has the pool open
(`plug`, last section).

## Findings, and what became of them

Findings 1 to 10 are those of the first run of this directory, against
the `padsim` with SHA-256 `1814330f…c2915fe1`. Each says what was
measured then and what the tree does now. 11 and 12 came from reading the
sources and were confirmed here with that binary.

1. **Feature 0x02 did not switch a Bluetooth DualShock 4.** Then: `hidraw-get
   slot=0 hidraw0 id=0x02 size=37 result=-1 error=Input/output error`,
   although the README and design 2.5 name 0x02 and 0x05. Now the
   Bluetooth table answers 0x02 with 37 bytes (MEASURED `hidraw-get slot=0
   hidrawN id=0x02 size=37 result=37`, `ds4-bt get-report id=0x02
   type=feature reply=37`). The switch itself cannot be shown under
   hid-sony, which asks 0x05 at probe; `--dump 'ds4-bt:hold' --get 0x02`
   shows it and `../test/run.py` checks it.
2. **One pad's disconnect held every other pad.** Then: `padsim` was one
   thread and the `UHID_DESTROY` write blocks while the kernel removes the
   device. In `ds4-bt:replug xbox-bt:full` the Xbox pad's left stick
   circle, whose steps are 23 ms apart, stood still for 291 ms, and a
   gesture press beside a leaving pad lasted 118 ms for 100. Now the
   request is written by a helper thread and the loop goes on. MEASURED
   over four runs: the largest gap in that circle is 48 to 51 ms (a step
   that the kernel's fuzz filter drops already makes 47), the same in
   `ds4-bt:replug xbox-bt:axes`, and the DualShock 4's press at 5000 ms,
   where the Xbox pad is removed, lasts 100.0 to 100.2 ms. `check.py`
   fails a section in which a circle stands still for 70 ms.

   The kernel's own times, on this one emulated processor (`removed took=`
   in the raw logs of the four runs): a hid-generic pad 50 to 58 ms, the
   Xbox clone 50 to 57 ms, a hid-sony pad 138 to 151 ms (in three runs 183
   to 199 ms beside an Xbox pad in its trigger ramps), the Steam clone 83
   to 90 ms. Two devices asked for together take the sum (a DualShock 4
   and the Steam clone: 232 to 239 ms each), so the kernel removes one
   after another. After `mode off` the last node was gone 813 to 881 ms
   after the rename with four uhid pads (eight nodes) and 463 to 525 ms
   with a DualShock 4 and both clones (six nodes). The first binary, which
   asked one after another, needed 482 ms for the four pads in one run and
   660 to 710 ms for the six nodes; a trial build of the present sources
   that also asked one after another needed 604 and 739 ms. Neither order
   is the faster one for both cases, and what makes the difference was not
   looked for. The three nodes of a hid-sony pad appear within 1 ms and go
   one after another, the last 81 to 130 ms after the first when the pad
   goes alone. A harness must not wait a fixed time after a mode change:
   the new `mode` line is written when the old nodes are gone.
3. **Not every node name ends in ` (sim)`, and the clones have no uinput
   parent in sysfs.** Design 2.3 and its identity rule have the node
   mirror accept a device by `phys`, a name ending in ` (sim)` and a uhid
   or uinput parent. hid-sony appends its suffix after the name: MEASURED
   `Wireless Controller (sim) Touchpad`, `Wireless Controller (sim)
   Motion Sensors`. A uinput device on 4.4 has no parent: MEASURED `sysfs
   /sys/devices/virtual/input/input1`, against
   `/sys/devices/virtual/misc/uhid/0005:054C:05C4.0001/input/input4` for
   a uhid pad. `phys` (`pacific-padsim/<slot>`) is on every node of both
   kinds. This is how the kernel is; `../README.md` (Devices) now says
   what to match on. The design rows are not part of this package.
4. **`/proc/<pid>/status` of 4.4 has no `NoNewPrivs:` line.** The flag
   can only be read from inside, with `prctl(PR_GET_NO_NEW_PRIVS)`.
   `padsim` now prints it in its start line (MEASURED `padsim: uid=2000
   gid=2000 groups=0 no_new_privs=1 uhid=4 uinput=3
   dir=/data/local/tmp/apptest`, in both the `padsim dropped` and the
   `padsim self` boots), and the launcher of this directory prints its
   own.
5. **The lab kernel already has input devices.** `event0` is `hbtp_vm`
   (two buttons, relative axes, no `phys`), and `mice` and `mouse0`
   exist. The first simulated node is `event1`. A reconnected pad gets
   the same event numbers again with a new `inputN`. Documented in
   `../README.md`.
6. **Axes with fuzz are filtered by the kernel.** hid-generic gives the
   Xbox sticks fuzz 255 and flat 4095 and the triggers fuzz 3 and flat
   63; the Steam clone asks for fuzz 256 on its pads and 128 on its
   accelerometer. MEASURED: a full stick circle reads 197 to 65338 of 0
   to 65535, and a lifted Steam pad that writes 0 stays at a remainder
   below the fuzz. A real pad under the same driver reads the same way.
   Axes without fuzz read exactly. Documented in `../README.md`.
7. **`pad-log` named the old pad's last events after the new pad.** Then:
   `0 - - mode settle=200 line=xbox-bt:hold`, `98 0 xbox-bt close`, `98 0
   xbox-bt stop`, `200 0 xbox-bt connect`, where the device that closed
   was the DualSense. Now `padsim` waits for the removal, logs the old
   device's last events in the old log and starts the new one afterwards:
   MEASURED `0 - - mode settle=200 line=xbox-bt:hold`, `200 0 xbox-bt
   connect`, and the new node 272 to 347 ms after the rename. `check.py`
   fails a log in which a line of a pad lies outside its connect and the
   end of its removal.
8. **The Xbox Bluetooth report is 17 bytes with its id.** Design 2.5 says
   16; `padsim` sends 17 and hid-generic decodes every field of it. The
   design row is not part of this package.
9. `padsim`'s README said nothing there had run against a kernel and
   listed the requests the kernel "is expected to" make. Under this kernel
   they all happened as listed, with one detail: over USB the driver asks
   0x81 before 0x02. The README now says so.
10. **The timeline starts up to 50 ms after `pad-mode` is written**, and
    where in that span is not the same in every boot. MEASURED: the same
    request, made 1500 ms after the write, is in `pad-log` at 1463 in one
    boot, at 1450 in another and at 1500 in a third. After a mode that had
    pads, the removal time of finding 2 and the 200 ms gap come on top.
    Times in `pad-log` count from the `mode` line; a harness takes its
    times from there. Documented in `../README.md`.
11. **The `axes` timeline pressed the digital trigger bits.** With the
    first binary under hid-sony: `BTN_TL2 1` at 2502 ms, `BTN_TL2 0` at
    3498 ms, `BTN_TR2 1` at 3502 ms, in the timeline that is meant to send
    no key. Now no key event comes (`sony`, `ds4-bt:axes`).
12. **A signal left the pads behind.** With the first binary: `signal 15:
    padsim exited status=0x000f ms=10`, and its nodes stayed, because
    `init` holds copies of the descriptors. Now see "Stop" above.

## What was not run

- No headset, no Android, no EventHub, no browser. Which key layout file
  Android picks and what a page sees are not shown here.
- hid-playstation, hid-microsoft, xpad and hid-steam do not exist in this
  tree or are not built; no newer kernel was booted.
- Modules, `CONFIG_SONY_FF`, and more than one processor (`-smp 1`, so
  that instruction counting makes the guest's clock repeatable). The
  removal times of finding 2 are from this one emulated processor with
  the lab configuration's timer; they are not the headset's. With one
  processor the helper thread and the loop never run at the same instant;
  that they do not disturb each other was run on the host only, in
  `../test/run.py` and under a thread sanitizer.
- The `loop` timeline, the `hz=` option, and a pad whose mode changes
  while a raw reader holds its hidraw node open.
- A request from the kernel to a pad that is being removed (`padsim` logs
  `request-dropped` and does not answer): no driver of this kernel made
  one. `SIGKILL`. A removal that the kernel refuses or never ends.
- `-icount shift=0,sleep=off`, which would make a boot repeat exactly
  and run faster than its timeline, stops this kernel right after `ASID
  allocator initialised` (MEASURED twice). What it needs was not looked
  for. The four scenarios run side by side for that reason.
