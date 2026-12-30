# The pad hook on the 4.4 kernel, under qemu

Lab only. One boot of this directory's Linux 4.4.302 under
`qemu-system-aarch64` in which PID 1 does what the lab loader does around
its pad hook and then calls the hook itself: `pads_start()` of
[../framework-pads.h](../framework-pads.h), the file the loader
compiles. Nothing of the hook is copied here. [../PADS.md](../PADS.md)
says what the hook is for.

**This is not the headset and not Android.** The kernel, the pad player
and the hook are the real ones. The guest tree is a small imitation of
the loader's, and three forks of PID 1 stand where Android stands.

| File | |
|---|---|
| `run.sh` | builds the kernel (the lab configuration plus `input/padsim/qemu/kernel.config`), the header and PID 1, boots once, checks, compares with `expected/` |
| `init.c` | PID 1: the loader's side, the guest tree, the call, the stand-ins and the steps |
| `header.py` | writes `framework-pad-files.h` with the image builder's own `pad_sim` and `pad_flags`, so the pad player passes the builder's checks |
| `transcript.py` | reads the console log, applies 43 checks, prints the transcript |
| `expected/transcript.txt` | the transcript of the run of 2026-12-30 |

## Run

```
input/padsim/build.sh                                  # the pad player, if not built
platform/pacific/linux44/pads-qemu/run.sh <kernel tree> [<build directory>]
```

`<kernel tree>` is the prepared source tree this directory's parent
builds. Tools as for `input/padsim/qemu/run.sh`: the LLVM of `make.sh`,
`qemu-system-aarch64`, `aarch64-linux-gnu-gcc` (or `CROSS_CC`), `cpio`,
`gzip`, `python3`. The kernel is the same as that harness builds;
`KERNEL_OUT=<its build>/kernel` reuses it. `UPDATE=1` writes
`expected/transcript.txt`.

MEASURED here: with the kernel built, a run takes about two minutes, 33 s
of it guest time. It prints `43 checks passed` and exits 0 when the
transcript equals the expected one.

The transcript is the same from run to run: MEASURED with five runs from
empty build directories (the first wrote `expected/`, the next four
compared equal and exited 0, each while a second qemu loaded the host),
and the console logs of three runs made before the mirror's last change
give the same transcript too. For that,
`transcript.py` puts the lines that arrive between two lines of the rig
in a fixed order, by writer and by event number. In which pass of the
mirror each node of a pad goes is not fixed: a form of `transcript.py`
that left the log socket's lines in their order of arrival passed all
checks in every run and, in one run, differed from `expected/` in three
lines.

## What stands for what

| Here | On the lab image |
|---|---|
| PID 1 up to the call: `/proc`, `/sys`, the kernel log as `logfd`, a tmpfs `/guest` with a private nosuid tmpfs `/dev` (`null`, `zero`, `random`, `urandom`, `socket/`), a RAM `/data` with `system/` and `local/tmp/`, `/framework-ld` bound at `/linkerconfig`, `chroot` | `fwlab` up to the line after its pivot |
| `pads_start()` | the same function |
| PID 1 afterwards | nothing. It stays root to look and to run the steps |
| `watcher`, UID 1000, group 1004: `inotify` on `/dev/input` for creations and removals, one `open` read-write per creation, no second try, close on `ENODEV` | Android's input reader, as the design of the hook read it in `EventHub.cpp` |
| `logd-stand-in`, UID 1036: a datagram socket `/dev/socket/logdw`, mode 0222 | Android's log daemon |
| forks with UID 2000 and no groups, one per command | the recovery shell user, and the trainer through it |
| one uinput descriptor of the rig, opened before the guest tree exists | nothing. It makes the devices that are not the pad player's |

`fs.protected_hardlinks` is set to 1, the stricter value.

## What the transcript shows

All MEASURED in this run and written in `expected/transcript.txt`.

- **The start** (`== the hook`). The hook's line, the player's line
  (`uid=2000 gid=2000 groups=0 no_new_privs=1 uhid=4 uinput=3`), and the
  kernel's account of both children: the player with UID 2000, no
  capability, descriptors 3 to 9 on the removed pool node; `pad-nodes`
  with UID 0, no groups, and `0000000008000009` in `CapPrm`, `CapEff`
  and `CapBnd`. `/dev` gained `.padsim` (0700) and `input` (0755) and
  nothing else. Seven pool descriptors exist, all the player's.
- **No way to uhid or uinput.** After each of 15 steps the rig walks
  `/dev`, `/data` and `/linkerconfig` of the guest for a node with
  either device number: 0 every time.
- **What the guest's users cannot do.** UID 2000, and UID 1000 with group
  1004, cannot list `/dev/.padsim` or create a file in `/dev/input`;
  UID 2000 cannot `mknod`, and cannot signal `pad-nodes`.
- **Why three capabilities.** A root process with `CAP_MKNOD` and
  `CAP_CHOWN` only gets `EPERM` from the `link()`.
- **A pad appears.** For `xbox-bt` the watcher reports
  `create event1 lstat=ok chr owner=1000:1004 mode=0660 dev=13:65
  open=ok id=0005:045e:0b13 phys="pacific-padsim/0"`, and input arrives
  on that descriptor. UID 2000 gets `EACCES` on the node; the owner and
  the group can open it.
- **It goes.** After `off`: the watcher's read gives `ENODEV`, then the
  removal of `event1`.
- **It comes back under the same number.** `event1`, device 13:65 again,
  now `input2` after `input1`.
- **Every kind of pad.** A DualShock 4 under hid-sony gives three nodes,
  a DualSense one; the uinput pads one (Xbox on USB) and two (Steam
  Controller); four uhid pads at once give eight. 20 creations in all,
  each with that owner and mode and opened at the first try, and 20
  removals.
- **Other devices stay out.** Three uinput devices of the rig are in the
  kernel as `event1` and never in `/dev/input`: unknown ids; the id of a
  uhid pad with the player's `phys` but not below uhid; a uinput id of
  the player without its `phys`.
- **One number, another device.** The rig makes a device that passes
  for the player's (see "accepted" in PADS.md), stops `pad-nodes`,
  replaces the device, and lets it go on. `pad-nodes` logs
  `remove event1 input21 replaced` and `publish event1 input22`; the
  watcher gets the removal and the creation, and opens the second
  device.
- **The stop.** UID 2000 writes `off`, waits for the player's `mode`
  line and sends `SIGTERM`: the player exits with status 0, `pad-log`
  ends with `exit signal=15`, no pool descriptor is left, `pad-nodes`
  stays. A mode written after that creates nothing.
- **The notice.** The log socket comes up after the hook and gets
  `simulated game controllers are enabled on this image: padsim
  <digest>`, then every line of `pad-nodes`.

## Findings on the way

- The pad player aborts at start without `/dev/urandom` in the guest
  while the kernel's random pool is not ready (`getentropy failed`; the
  hook then logs `PacificPadSim unavailable: padsim exited status=6` and
  returns). The loader's `/dev` has the node
  (`../framework-allocator.h:56`); the rig's first `/dev` did not.
- `pad-log` has one `open` per uhid pad however many processes open its
  node. It cannot be used to tell whether a reader has the node.
- The watcher may see the new node while it still has two links: the
  mirror has linked it and not yet removed its staging name. Nothing
  reads the count.
- The nodes of pads that start together appear one after the other,
  60 ms apart in this run (the eight nodes of four pads: 0.42 s from
  the first to the last). INFERRED cause: before it publishes a node the
  mirror opens and closes it to ask the device who it is, and closing an
  event device waits for the kernel's readers (READ
  `drivers/input/evdev.c`, `evdev_detach_client`, `synchronize_rcu`).
- Two things about sysfs of this kernel that the mirror allows for
  ([../PADS.md](../PADS.md), "What the hook does") do not show in the
  run of this directory. They were MEASURED with a variant of this rig
  that is not in the tree: a copy of `framework-pads.h` without the
  mirror's 50 ms pause, PID 1 with the steps after "Android's side
  starts" replaced by rounds of the four uhid pads (eight nodes a
  round, 3 s on and 2 s off), and qemu without instruction counting.
  - With the two allowances taken out of the copy, a node was removed
    and published again while its device lived: 5 of 480 nodes in 60
    rounds on one processor, and 1 of 800 in 100 rounds on two (those
    with 1 s on). The lines of one: `pad-nodes remove event6 input495
    gone` in the pass that removed `event5`, the watcher's `delete
    event6 descriptor=open`, `pad-nodes publish event6 input495` 45 ms
    later, and the watcher's `create event6 ... open=ENODEV`. That is
    the listing that leaves out a live entry. In the same two runs 46
    and 64 removals were logged as `changed`: the `dev` file was gone
    before the link.
  - A pad that is never published because a look fell between the link
    and the `dev` file did not happen in these 1280 devices. An earlier
    run on one processor, with the same change to the mirror, had it
    once in 400: `input337` was registered and got no `publish` and no
    `cannot publish` line.
    The host test makes the case with a made-up sysfs.
  - With the mirror of this tree, on two processors, 60 rounds: 480
    devices, 480 `publish` lines, 480 `remove ... gone` lines, every
    creation opened at the first try, no node removed while the watcher
    still had it open. On one processor, 60 rounds: the same numbers.
  - A round that is too short for eight publishes shows something else:
    with the mirror of this tree, 1 s on and a loaded host, in 100
    rounds on two processors, one device went before the mirror
    reached it and one while its node was checked
    (`cannot publish event8 input519 step=2 errno=19`), and one node
    was published as its device went (the watcher's open: `ENODEV`).
    That is a pad shorter-lived than the 0.5 s and more the mirror needs
    for eight nodes, not one of the two cases.
- A run of the same rig with the `chown` step taken out of the hook
  (compiled with the three step macros of `framework-pads.h` redefined)
  failed 7 of the 42 checks the rig had then: nodes of `0:0`,
  `open=EACCES`.

## What it does not show

- Android: that its input reader opens the node, loads a key layout from
  `/data/system/devices`, or that its log daemon takes the datagram.
- The lab image: its recovery, its security policy, its `/dev` in full,
  the loader's own code before and after the call.
- The step that asks the device behind the staged node who it is
  failing because the number went to another device. In the run of this
  directory it always agreed; without the pause it failed for a device
  that went away meanwhile (above); the host test in `../test_pads.py`
  covers the disagreement with a made-up device table.
- How often the two sysfs cases above happen with the 50 ms pause. In
  the run of this directory they were not seen.
- A headset.
