# Simulated game controllers in the Android 14 RAM lab

Lab only, and off unless asked for. With `--pad-sim` the lab image starts
the pad player ([`input/padsim`](../../../input/padsim/README.md)), which
makes game pads in the kernel through uhid and uinput, and a second
process that shows their event nodes to Android. The guest never gets a
uhid or uinput node.

**Nothing of this has run on a headset.** The hook's own code has run on
the 4.4 kernel of this directory under qemu ([pads-qemu/](pads-qemu)),
with stand-ins for Android. Whether Android's input reader opens the
nodes, and whether a page sees a pad, only the headset can show. Each
claim below says whether it was MEASURED here, READ in a source, or is
INFERRED.

The lab's own runner is not in this repository, and the copies of
`framework-loop.c` and `lineage_lab.py` here are older than the lab's.
[Carrying the hook to another copy](#carrying-the-hook-to-another-copy)
lists every line.

## What the hook does

`pads_start()` in [framework-pads.h](framework-pads.h) is called once by
the lab loader `fwlab`, as root, right after it has entered the guest's
tree and before it starts the first guest process. In this order:

1. It refuses if the guest's `/dev` has a `uhid` or `uinput` entry, and
   reads the two device numbers from `/sys/class/misc/uhid/dev` and
   `/sys/class/misc/uinput/dev`.
2. It makes `/dev/input` (0755, kept if it exists) and the staging
   directory `/dev/.padsim` (0700, root). Both are on the guest's private
   `/dev`.
3. The pool: it makes one node `/dev/.padsim/pool` (0600) for uhid, opens
   it four times and removes it, then the same for uinput with three
   opens. The loader exits if a node cannot be removed. In this tree no
   other process exists in the guest at this point (with the input lab
   staged there is one, see [What is accepted](#what-is-accepted)), and
   the directory is closed to every user but root.
4. It writes the key layouts the pad player brings to
   `/data/system/devices/keylayout/` (0644), and with
   `--pad-sim-nofallback` its key character maps to
   `/data/system/devices/keychars/`. A file that exists is not written
   over; the hook then logs `key layouts not installed` and goes on.
5. Child `padsim`: descriptor 0 is the guest's `/dev/null`, 1 and 2 are
   the kernel log, 3 to 9 are the pool, everything else is closed. Then
   `setgroups(0)`, `setgid(2000)`, `setuid(2000)`, `no_new_privs`, an
   empty environment, and
   `/linkerconfig/padsim --uhid 3,4,5,6 --uinput 7,8,9`, the start line of
   the pad player's README. The loader closes its copies of the pool.
6. Child `pad-nodes`: UID 0 without groups, with `CAP_CHOWN`, `CAP_FOWNER`
   and `CAP_MKNOD` in its permitted, effective and bounding sets and no
   other capability, `no_new_privs`. It keeps only the kernel log open.
7. One line in the kernel log (below).

Between 5 and 6 the loader waits 200 ms and looks whether the player is
still there, so the hook adds that much to the loader's start.

`pad-nodes` looks at `/sys/class/input/event*` every 50 ms. A device is
the pad player's when all of this holds, read from sysfs alone:

| | uhid pad | uinput pad |
|---|---|---|
| place | `devices/virtual/misc/uhid/<BUS>:<VID>:<PID>.<N>/input/inputM` | `devices/virtual/input/inputM` |
| `phys` | `pacific-padsim/0` to `/3` | the same |
| `id/vendor`, `id/product` | 054c:05c4, 054c:09cc, 054c:0ce6, 054c:0df2, 045e:0b13, 045e:02fd, and equal to the ids in the place | 045e:0b12, 28de:1302 |
| `eventN/dev` | major 13 | major 13 |

The name is not used: hid-sony appends to it. For such a device it

1. makes `/dev/.padsim/eventN` with `mknod`, mode 0660, umask 0;
2. opens that node and asks the device for its ids and `phys`
   (`EVIOCGID`, `EVIOCGPHYS`); they must be the ones sysfs gave, or the
   node is dropped. The kernel may have given the number to another
   device since sysfs was read;
3. `chown 1000:1004`;
4. `link()` into `/dev/input/eventN`, then removes the staging name.

The node so appears in the watched directory in one step, as a device of
`system:input` with mode 0660. Nodes are published one after the other:
MEASURED under qemu, the eight nodes of four pads that started together
appeared 60 ms apart, the last one 0.5 s after its device. INFERRED
cause: step 2 closes the node again, and closing an event device waits
for the kernel's readers (READ `drivers/input/evdev.c`,
`evdev_detach_client`). `pad-nodes` remembers the link target of
`/sys/class/input/eventN` and the device number behind every node it
published. When the device is gone it removes the node. When the same
event number shows another input device or another number, it removes
the node and publishes a new one, so that a watcher of the directory
gets a removal and a creation.

Two things about sysfs of Linux 4.4 that the mirror allows for (READ
`drivers/base/core.c`, `device_add` and `device_del`, and
`fs/kernfs/dir.c`, `kernfs_dir_pos`; both MEASURED under qemu with a
mirror that does not pause, see [Checks](#checks)):

- The kernel makes the link `/sys/class/input/eventN` before the file
  `eventN/dev`, and removes the file first. A device that passes the
  table but has no readable `dev` is not decided: the next look starts
  again. A published node whose `dev` is gone is removed as `gone`.
- A listing of `/sys/class/input` can leave out an entry that is there
  while another entry is removed. Before a node is removed because the
  listing did not show it, the link is read by its name; the node stays
  when the link still leads to the same device.

Every line of `pad-nodes` goes to the kernel log, and as one datagram to
`/dev/socket/logdw` with tag `PacificPadSim`, in the format of Android's
log daemon (READ in AOSP android-14.0.0_r50 `system/logging/liblog`;
MEASURED only against a socket that stands in for a listener). In this
tree no log daemon is started: the loader binds that socket itself and
a UID 2000 child writes what arrives to `/data/local/tmp/fw-start`
(READ `framework-zygote.h:179-199`). The hook's datagrams pass that
child's filter (main buffer, priority 5), so the lines are expected in
that file as `PacificPadSim <text>`: INFERRED from the two sources, not
run. `logcat` applies only to a copy of the loader that starts a real
log daemon.

## Building an image with it

Build the pad player first (`input/padsim/build.sh`; it writes
`input/padsim/build/padsim`, a static arm64 program). Then add to the
`lineage_lab.py` command of an activity guest:

```
--pad-sim ../../../input/padsim/build/padsim \
--pad-sim-sha256 <the 64 hexadecimal digits you recorded for that file>
```

and, for the lab option "nofallback" of the pad player's README,
`--pad-sim-nofallback`.

| The builder | |
|---|---|
| requires | `--activities` (the guest with its own `/dev` and Android's input stack); both options together; `CONFIG_UHID=y`, `CONFIG_INPUT_UINPUT=y` and `CONFIG_INPUT_EVDEV=y` in the kernel's `.config` |
| checks the player | not a link; at most 8 MiB; the digest; ELF, 64 bit, little endian, arm64; no interpreter segment (the guest's linker configuration is not for it) |
| takes the layouts | from `keylayout/` beside the player's `build/` directory, with `--pad-sim-nofallback` also `keychars/`. Every name must be `Vendor_xxxx_Product_xxxx.kl` or `.kcm` in lower-case hexadecimal, every file plain ASCII text of at most 64 KiB |
| stages | the player as `/framework-ld/padsim` (0755) in the ramdisk, which the loader binds at `/linkerconfig` in the guest |
| compiles | `fwlab` with `-DTEST_PAD_SIM=1` and a generated `framework-pad-files.h` in its temporary directory: the digest, and the layout files as byte arrays |

Without `--pad-sim` the flag is `-DTEST_PAD_SIM=0`, nothing of the hook
is compiled and the ramdisk has no player. MEASURED with NDK r30 and
r28c: the compiled `fwlab` is byte for byte the one of the commit
before, when that commit's `framework-loop.c` gets blank lines where
this one has its eight, so that the line numbers `check()` prints agree.

`HID_SONY` is not required by the builder. Without it a DualShock 4 has
no driver that understands it (the pad player's README).

## Carrying the hook to another copy

Three places. Nothing else in the tree changes.

**1. `framework-pads.h`**: copy it beside `framework-loop.c`, unchanged.
It needs from the file that includes it: `_GNU_SOURCE` defined first,
`static int logfd` (the kernel log, open for writing), and the macros
`logmsg(...)` and `check(x)` as `framework-loop.c:71-72` has them. It
refuses to compile unless `ALLOCATOR` and `TEST_ZYGOTE` are 1.

**2. `framework-loop.c`**: two additions.

At file scope, after `logfd`, `logmsg` and `check` are defined and before
the function that builds the guest tree. Here it stands directly above
the comment over `static void run_app_checks(void) {`:

```c
#if TEST_PAD_SIM
#include "framework-pads.h"
#endif
```

In that function, directly after the line
`    check(!chroot(".") && !chdir("/"));`:

```c
#if TEST_PAD_SIM
    pads_start();
#endif
```

Leave both of those existing lines as they are, byte for byte, and once
in the file: `openxr/prism14/input-lab/stage.py` finds its own places by
them. If your copy has that tool's `lab_input_start();` after the pivot
line, put the three lines after it.

What must be true where the call stands (all are in this tree; READ
`framework-loop.c`, `framework-allocator.h:46-62`):

- the process is root with all capabilities, and no process of the guest
  has been started. The input lab's `lab_input_start();` forks a UID 2000
  worker with a uinput descriptor of its own before this call (READ
  `openxr/prism14/input-lab/framework-input.h`); that worker cannot
  enter `/dev/.padsim`, and [What is accepted](#what-is-accepted) says
  what it could do;
- its root is the guest's tree, and `/dev` there is the loader's own
  tmpfs with `null` and `urandom`. Without `urandom` the player aborts
  at start while the kernel's random pool is not ready (MEASURED under
  qemu: `getentropy failed`, then the hook's `padsim exited status=6`);
- `/sys` and `/data` of the guest are mounted, and `/data/system`
  exists;
- `/linkerconfig` shows the ramdisk's `/framework-ld`;
- `logfd` is open. The loader closes it only after its drop to UID 2000.

The loader must not wait for "any child": the pad player is its child
and ends when it is told to. This tree waits only for children it names
(`framework-loop.c:346`, `:403`).

**3. `lineage_lab.py`**: six additions.

| What | Where |
|---|---|
| `PAD_FILES`, `pad_sim(args)`, `pad_flags(pads, root, config)`: copy the three whole | module level; here above `public_key` |
| `self.pads = pad_sim(args)` | `Lineage.__init__`; here after `self.monado = monado_pair(args)` |
| `*pad_flags(self.pads, root, config),` | one more element of the argument list that compiles `framework-loop.c`. `root` is the temporary directory that list passes with `-I`; `config` is the set of lines of the kernel's `.config` |
| `if self.pads:` / `add("framework-ld/padsim", self.pads[0], 0o755)` | after the ramdisk entry `dir /framework-ld 0755 0 0`; here below the IMU reader's `add` |
| the three `cli.add_argument` lines for `--pad-sim` (`type=Path`), `--pad-sim-sha256`, `--pad-sim-nofallback` (`action="store_true"`) | with the other options |
| `require(not args.pad_sim or args.activities, "--pad-sim requires --activities")` | with the other option rules, before the image is built |

`pad_sim` reads its three options with `getattr`, so code that builds a
`Lineage` from a short list of options keeps working. It needs `os`,
`re`, `stat`, `struct`, `hashlib` and `require`, which the file already
imports.

Then run `test_pads.py` in the copy, with `ANDROID_NDK_HOME` set: it
compiles the copy's loader with the copy's own compiler flags, with the
option off and on. The test reads the pad player's key layouts from
`input/padsim` three directories above itself. A copy that does not sit
at `platform/pacific/linux44` of a tree with `input/padsim` names that
directory:

```
PADSIM_SOURCE=<this repository>/input/padsim ANDROID_NDK_HOME=<ndk> python3 -B test_pads.py
```

MEASURED with a copy of this directory in another place: without the
variable every test that needs the player's files fails with `no pad
player's directory at ...: set PADSIM_SOURCE ...`; with it and an NDK
the 32 tests run, one of them skipped (the input lab's `stage.py` is
looked for by the same relative path and has no variable).

## How to tell that it worked

From the recovery shell (UID 2000). Programs are named by their full
path, as the pad player's README does for the guest. That the recovery's
toybox has the `dmesg` and `grep` applets is INFERRED from
[FRAMEWORK-LOOP.md](FRAMEWORK-LOOP.md), which uses both by their short
names; none of these lines has been typed on a headset.

```
/system/bin/toybox dmesg | /system/bin/toybox grep -e PacificPadSim -e pad-nodes -e padsim:
```

On a good start, three lines (MEASURED under qemu, digests shortened
here):

```
padsim: uid=2000 gid=2000 groups=0 no_new_privs=1 uhid=4 uinput=3 dir=/data/local/tmp/apptest
pacific-fw: PacificPadSim: simulated game controllers are enabled on this image. padsim pid=240 sha256=3b87... uhid=4 uinput=3, pad-nodes pid=241, input files=4 sha256=...
pacific-fw: pad-nodes pid=241 uid=0 gid=0 groups=0 capabilities=0x08000009 no_new_privs=1
```

`sha256=` after `padsim` is the digest given with `--pad-sim-sha256`.
`padsim: /data/local/tmp/apptest/pad-log: No such file or directory`
after them means only that the directory did not exist yet when the
player started (MEASURED); it looks again at every mode.

The kernel's own account, with the two pids of the first line:

```
/system/bin/toybox cat /proc/240/status     # Uid: 2000 2000 2000 2000   CapEff: 0000000000000000
/system/bin/toybox cat /proc/241/status     # Uid: 0 0 0 0   CapPrm, CapEff, CapBnd: 0000000008000009
```

`0000000008000009` is `CAP_CHOWN` (bit 0), `CAP_FOWNER` (3) and
`CAP_MKNOD` (27). Linux 4.4 has no `NoNewPrivs:` line there; the two
start lines carry it.

Then a pad. The directory first, if the lab's push has not made it:

```
/system/bin/toybox mkdir -p /data/local/tmp/apptest && /system/bin/toybox chmod 755 /data/local/tmp/apptest
echo 'xbox-bt:hold' > /data/local/tmp/apptest/pad-mode.new \
  && /system/bin/toybox chmod 644 /data/local/tmp/apptest/pad-mode.new \
  && /system/bin/toybox mv -f /data/local/tmp/apptest/pad-mode.new /data/local/tmp/apptest/pad-mode
/system/bin/toybox cat /data/local/tmp/apptest/pad-log
/system/bin/toybox dmesg | /system/bin/toybox grep pad-nodes
```

`pad-log` starts with `0 - - mode settle=0 line=xbox-bt:hold` and has a
`connect id=045e:0b13` line: the player made the device. The kernel log
gains

```
pacific-fw: pad-nodes publish event5 input7 dev=13:69 id=045e:0b13 phys=pacific-padsim/0
```

with the numbers the kernel chose: the node is in the guest's
`/dev/input`. After `off`, written the same way, the log gains
`pad-nodes remove event5 input7 gone errno=0`.

The same lines without the kernel log, in this tree (INFERRED, see
[What the hook does](#what-the-hook-does); the file is the loader's
capture of the guest's log socket and belongs to UID 2000):

```
/system/bin/toybox grep PacificPadSim /data/local/tmp/fw-start
```

Its first line of the hook is `PacificPadSim simulated game controllers
are enabled on this image: padsim <digest>`.

What the recovery shell cannot see:

- The guest's `/dev`. The loader has its own mount namespace
  (`framework-loop.c:460`), so `/dev/input` of the recovery is another
  directory. List the guest's from inside it, for example from the lab's
  `run` script: `/system/bin/toybox ls -ln /dev /dev/input`. Expected:
  no `uhid`, no `uinput`, and in `/dev/input` only `eventN` nodes of
  `1000 1004` with `crw-rw----`.
- Whether Android opened the node. An `open` line in `pad-log` does not
  tell: MEASURED under qemu, a uhid pad logs one `open` right after
  `start` and nothing more while four processes open its node and three
  of them close it again, so the line comes from a reader inside the
  kernel. Android's log has `could not open` from the input reader when
  an open fails (AOSP `EventHub.cpp:2259-2263`, READ for the design of
  this hook, not again here); in this tree Android's log is the file
  `/data/local/tmp/fw-start` named above. The test page of the browser
  workloads is where a pad that went all the way would show.

### When the first line is another one

| Kernel log | Meaning |
|---|---|
| no line with `PacificPadSim` | the loader was built without `-DTEST_PAD_SIM=1`, or did not reach the pivot |
| `PacificPadSim refused: /dev/uhid exists in the guest` (or `uinput`) | the guest's `/dev` is not the private one, or something made the node. Nothing was started |
| `PacificPadSim unavailable: the kernel has no uhid` (or `uinput`) | the kernel lacks the option |
| `PacificPadSim unavailable: directories errno=N` | `/dev/input` or `/dev/.padsim` could not be made. `errno=17`: `/dev/.padsim` was there, so the hook ran twice; that directory is left alone |
| `PacificPadSim unavailable: pool errno=N` | `mknod` or `open` of the pool failed |
| `PacificPadSim key layouts not installed errno=N` | the pads still run, with Android's own layouts |
| `PacificPadSim unavailable: padsim exited status=N` | the player ended within 200 ms. `N` is the wait status: 6 an abort (no `/dev/urandom`), 512 a descriptor or usage error, 768 the drop to UID 2000 failed, 32512 `/linkerconfig/padsim` could not be run |
| `failed framework-pads.h line=N errno=N` | a `fork` failed or the pool node could not be removed; the loader stopped |
| `pad-nodes cannot give up its privileges errno=N` | no node will be shown |
| `pad-nodes cannot publish eventN inputM step=S errno=E` | step 1 `mknod`, 2 the device is not the one sysfs described, 3 `chown`, 4 `link`. A device that went away meanwhile gives this once. Otherwise it is tried 20 times, then `pad-nodes gave up on ...`. `step=4 errno=17`: something else put a node of that name into `/dev/input` |
| `pad-nodes more than 48 event devices: eventN waits` | the kernel has more event devices than the mirror keeps track of. Said once; a device that waits is looked at when another one goes |

In every `unavailable` and `refused` case the loader goes on and the
guest starts without pads. A start that failed after it made
`/dev/.padsim` removes that directory again; `/dev/input` stays, empty.

Two cases have no line. A pad that waits for its `dev` file (above) is
silent until it is published. And nothing watches `pad-nodes`: if it
ends, the nodes it published stay, no new node appears, and the only
sign is that `/proc/<its pid>` is gone or shows `State: Z`.

## Steering and stopping

`pad-mode` and `pad-log` are the pad player's; its README has the
devices, timelines and options. Always write `pad-mode.new`, `chmod 644`
and `mv -f`, as above.

To stop, in the order of the pad player's README:

```
echo off > /data/local/tmp/apptest/pad-mode.new \
  && /system/bin/toybox chmod 644 /data/local/tmp/apptest/pad-mode.new \
  && /system/bin/toybox mv -f /data/local/tmp/apptest/pad-mode.new /data/local/tmp/apptest/pad-mode
/system/bin/toybox cat /data/local/tmp/apptest/pad-log     # until the first line ends in line=off
kill -TERM 240                                             # sh builtin; the padsim pid of the start line
```

`pad-log` then ends with `exit signal=15`. The loader closed its copies
of the pool at the start, so nothing keeps a pad alive (MEASURED under
qemu: UID 2000 may send the signal, the player exits with status 0, no
process holds a pool descriptor afterwards). `off` alone is enough
between runs; the player then idles at 20 looks per second.

- **There is no second start.** The pool is gone with the player. A mode
  written afterwards does nothing (MEASURED); boot the image again.
- `pad-nodes` cannot be stopped by UID 2000 (MEASURED: `EPERM`) and does
  not need to be. It goes with the boot.
- The loader does not collect the ended player, so its pid stays in
  `/proc` with `State: Z` until the loader ends (INFERRED from the
  loader's `waitpid` calls; the qemu rig collects it).

## What the trainer expects

The trainer of [browser/pacific/workloads](../../../browser/pacific/workloads/README.md)
needs this from the image, all under `/data/local/tmp/apptest/`:

| | |
|---|---|
| the directory | present and writable by UID 2000. The hook does not make it; the lab's push or the `mkdir` line above does |
| `pad-mode` | read by the player. The trainer writes `pad-mode.new`, `chmod 644`, `mv -f`, each with `/system/bin/toybox` |
| `pad-log` | written by the player (0644, UID 2000), read with `/system/bin/toybox cat`. The trainer asks once with `off` and looks for the player's `mode` line, every 0.2 s for 3 s; without it every game pad state is recorded as `not run` |
| the player | started by this hook with the default directory, which is that one |

One trap: [FRAMEWORK-LOOP.md](FRAMEWORK-LOOP.md) runs `chmod 0444
apptest/*` after its push. If `pad-log` exists by then it becomes
read-only for its owner too, and the player plays without a log (it says
so in the kernel log, once per mode). Run that `chmod` before the first
`pad-mode` is written, or give the file back with
`/system/bin/toybox chmod 644 /data/local/tmp/apptest/pad-log`. INFERRED
from the player's source (`padsim.c`, `open_log`); not run.

## What is accepted

- UID 2000 is the recovery shell's user and the user of every uploaded
  test. A process of that user can stop the player, and can write
  `pad-mode`. The player's descriptors include one for writing to the
  kernel log, which the player uses for its start line and for one line
  per mode when it has no log.
- Whoever holds a uinput descriptor can make a device with the player's
  `phys` and one of its two uinput ids, and `pad-nodes` will show it.
  In this tree only the loader and the player ever hold one. With the
  input lab staged (`openxr/prism14/input-lab/stage.py`) there is a
  third holder: that lab's UID 2000 worker, forked before this hook,
  has a uinput descriptor of its own (READ its `framework-input.h`). A
  uhid pad cannot be imitated through uinput: its place in sysfs is
  checked (MEASURED under qemu; the reverse, a uinput id below uhid, in
  the host test).
- Key layouts and key character maps under `/data/system/devices/` apply
  to real pads with those ids too, on that image.
- `pad-nodes` runs for the life of the boot: one directory listing and
  one `readlink` per event device 20 times a second, and one small read
  per shown node. Its cost on the headset has not been measured.
- `pad-nodes` keeps track of 48 event devices. More than that wait, with
  one line in the log.

## Checks

MEASURED on a build host, 2026-12-30. Commands are run in this
directory.

| Check | Command | Result |
|---|---|---|
| The options, the player's checks, the staged file and its digest, the generated header, an image without the option; the sysfs filter and the mirror sequence against a made-up `/sys` and `/dev` with the kernel's directory events (a regular file stands for the device node, the three privileged steps are replaced); a device whose `dev` file comes later, and a listing that leaves out a live device; a start that fails; the log datagram; the two places in `framework-loop.c`; `stage.py` of the input lab on a copy | `python3 -B test_pads.py` | 32 tests, 2 skipped without an NDK |
| The same plus the loader compiled for arm64 with the builder's own flags (`-Werror -Wall -Wextra`), option off and on | `ANDROID_NDK_HOME=<ndk> python3 -B test_pads.py` | 32 tests with NDK r30 and with r28c, no warning |
| The hook's own code on Linux 4.4.302 of this directory under qemu: pool, player as UID 2000, `pad-nodes` with three capabilities, a watcher as UID 1000 with group 1004 in Android's place | `pads-qemu/run.sh <kernel tree>` | 43 checks; [pads-qemu/expected/transcript.txt](pads-qemu/expected/transcript.txt) |

The qemu run shows, on that kernel: every node arrives as `1000:1004`
0660 with one creation event and opens at the first try, for uhid pads
under hid-generic and hid-sony (three nodes) and for the uinput pads;
UID 2000 gets `EACCES` on a node; a disconnect removes it; the same pad
comes back with the same event number and another input device; a
device swapped behind one event number while `pad-nodes` was stopped
gives a removal and a creation; devices of another creator are never
shown; no node of uhid or uinput exists in the guest after any step;
with `fs.protected_hardlinks=1` the `link()` is refused without
`CAP_FOWNER`.

The two sysfs cases of [What the hook does](#what-the-hook-does) do not
show in that run. They were MEASURED on the same kernel with a variant
of the rig that is not in this tree: the mirror without its pause, and
rounds of four uhid pads ([pads-qemu/README.md](pads-qemu/README.md),
"Findings on the way"). Without the mirror's two allowances, 5 of 480
nodes on one processor and 1 of 800 on two were removed and published
again while their device lived; with them, none of 480 on two
processors and none of 480 on one, and every removal was logged as
`gone`. The pad that is never published was seen once in 400 devices in
an earlier run of that kind and in none of the runs named here; the host
test makes both cases with a made-up sysfs.

## Not checked here

- Anything on a headset: the image, the recovery's applets, the lab's
  runner, Android's input reader, the browser.
- The kernel's security policy on the lab image. The hook uses `mknod`,
  `chown`, `link`, `capset` and a write to the log socket from the
  loader's context.
- `fs.protected_hardlinks=0`. The qemu run sets 1, the stricter value;
  with 0 `CAP_FOWNER` is not needed (READ Linux 4.4 `fs/namei.c`,
  `may_linkat`).
- The check of step 2 finding another device behind the number. The
  host test covers it with a made-up device table; under qemu it agreed
  whenever the device was still there.
- How often the two sysfs cases happen with the 50 ms pause, and on the
  headset's four processors.
- The capture file `/data/local/tmp/fw-start` with the hook's lines in
  it: no Android ran here.
- Android's log daemon itself, and Android loading the installed key
  layouts and key character maps.
- A copy of the loader that differs from this tree's.
