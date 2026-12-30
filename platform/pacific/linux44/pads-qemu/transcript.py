#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""Reads the console log of the pad hook's boot under qemu, checks it, and
prints a transcript that does not change from run to run.

    transcript.py RAW-LOG FRAMEWORK-PAD-FILES.H PADSIM > TRANSCRIPT     exit 1 if a check failed

The log has lines of five writers (init.c): the rig, the hook, the pad
player, the watcher that stands for Android's input reader, and the
socket that stands for Android's log. The rig's lines are in order. The
others arrive beside them; between two lines of the rig they are grouped
by writer and, for the nodes of one pad that the kernel makes together,
ordered by event number. Lines about the same node keep their order. That
holds for the log socket too: it gets the mirror's lines, and in which
pass of the mirror each node of a pad goes differs from run to run.
"""
import hashlib
import re
import sys

WRITERS = (("pacific-fw: ", "hook"), ("padsim: ", "padsim"), ("@W ", "watcher"), ("@D ", "log socket"))
checks = []


def check(passed, text):
    checks.append(("ok  " if passed else "FAIL") + " " + text)
    return passed


def event_number(text):
    found = re.search(r"\bevent(\d+)\b", text)
    return int(found.group(1)) if found else -1


def parse(path):
    """[(title, [(writer, text), ...]), ...] with the rig's lines as ("rig", text)."""
    steps = []
    for raw in open(path, errors="replace"):
        line = re.sub(r"^\[ *[0-9.]+\] ", "", raw.rstrip("\n"))
        if line.startswith("@# "):
            steps.append((line[3:], []))
        elif not steps:
            continue
        elif line.startswith("@| "):
            steps[-1][1].append(("rig", line[3:]))
        elif line.startswith("@L "):
            steps[-1][1].append(("rig", "pad-log: " + line[3:]))
        else:
            for prefix, writer in WRITERS:
                if line.startswith(prefix):
                    steps[-1][1].append((writer, line[len(prefix):]))
    return steps


def ordered(lines):
    """The rig's lines in place; the others grouped behind the rig's line they followed."""
    out, beside = [], []

    def flush():
        for _, writer in WRITERS:
            mine = [text for w, text in beside if w == writer]
            if writer in ("hook", "watcher", "log socket"):
                mine.sort(key=event_number)
            out.extend((writer, text) for text in mine)
        beside.clear()

    for writer, text in lines:
        if writer == "rig":
            flush()
            out.append((writer, text))
        else:
            beside.append((writer, text))
    flush()
    return out


def main():
    raw, header, player = sys.argv[1:]
    header = open(header).read()
    digest = re.search(r'#define PADS_SHA256 "([0-9a-f]{64})"', header).group(1)
    files = re.search(r'#define PADS_FILES_SHA256 "([0-9a-f]{64})"', header).group(1)
    steps = [(title, ordered(lines)) for title, lines in parse(raw)]
    everything = [(title, writer, text) for title, lines in steps for writer, text in lines]

    def of(writer, pattern="", title=""):
        return [text for t, w, text in everything
                if w == writer and re.search(pattern, text) and title in t]

    check(steps and steps[-1][0] == "end", "the run reached its end")
    check(digest == hashlib.sha256(open(player, "rb").read()).hexdigest(),
          "the digest compiled into the hook is the pad player's")

    # The start.
    start = of("hook", r"^PacificPadSim: simulated game controllers are enabled")
    check(len(start) == 1 and f"sha256={digest} uhid=4 uinput=3" in start[0] and
          f"input files=4 sha256={files}" in start[0], "the hook's start line names the player and the pool")
    check(not of("hook", r"PacificPadSim (refused|unavailable)|not installed|^failed |cannot give up|gave up|cannot publish"),
          "the hook reported no failure")
    check(of("padsim", r"^uid=2000 gid=2000 groups=0 no_new_privs=1 uhid=4 uinput=3 dir=/data/local/tmp/apptest$"),
          "the pad player started as uid 2000 without groups, with no_new_privs and the whole pool")
    status = of("rig", r"^padsim ", "the hook")
    check("padsim Uid: 2000 2000 2000 2000" in status and "padsim Gid: 2000 2000 2000 2000" in status and
          "padsim CapPrm: 0000000000000000" in status and "padsim CapEff: 0000000000000000" in status and
          "padsim PPid: the loader" in status, "the kernel says the same of the pad player, with no capability")
    check([line for line in status if " fd " in line and not line.endswith(" pipe:")] ==
          ["padsim fd 0 -> /dev/null", "padsim fd 1 -> /kmsg (deleted)", "padsim fd 2 -> /kmsg (deleted)"] +
          [f"padsim fd {n} -> /dev/.padsim/pool (deleted)" for n in range(3, 10)],
          "its descriptors are the null device, the kernel log, the pool as 3 to 9, and a pipe of its own")
    status = of("rig", r"^pad-nodes ", "the hook")
    three = "0000000008000009"  # CAP_CHOWN 0, CAP_FOWNER 3, CAP_MKNOD 27
    check("pad-nodes Uid: 0 0 0 0" in status and "pad-nodes Groups: none" in status and
          "pad-nodes CapInh: 0000000000000000" in status and
          all(f"pad-nodes {name}: {three}" in status for name in ("CapPrm", "CapEff", "CapBnd")),
          "pad-nodes is root with CAP_CHOWN, CAP_FOWNER and CAP_MKNOD and nothing else, also in the bounding set")
    check(of("hook", rf"^pad-nodes pid=\d+ uid=0 gid=0 groups=0 capabilities=0x0{three[9:]} no_new_privs=1$"),
          "pad-nodes says the same and has no_new_privs")
    check(not [line for line in status if "pool" in line or "uhid" in line or "uinput" in line],
          "pad-nodes holds no descriptor of the pool")
    holders = of("rig", r"^pool descriptors held", "the hook")
    check(holders == ["pool descriptors held by padsim: 7", "pool descriptors held in all: 7"],
          "after the start only the pad player holds the pool")
    before = of("rig", r"^  /dev", "before the hook")
    after = of("rig", r"^  /dev", "the hook")
    check(sorted(set(after) - set(before)) == ["  /dev/.padsim dir 0700 0:0", "  /dev/input dir 0755 0:0"],
          "the hook added two directories to /dev and nothing else")
    check(len(of("rig", r"^  /data/system/devices/keylayout/Vendor_28de_Product_130[2-5]\.kl file 0644 0:0$")) == 4,
          "the four key layouts are installed, readable by all")

    # No way to uhid or uinput, ever.
    counts = of("rig", r"^nodes of uhid or uinput in the guest: ")
    check(len(counts) >= len(steps) - 2 and all(line.endswith(": 0") for line in counts),
          f"no node of uhid or uinput in the guest after any of {len(counts)} steps")
    reach = of("rig", "", "what the guest's users can reach")
    for wanted in ("uid 2000: list /dev/.padsim: EACCES", "uid 1000 with group 1004: list /dev/.padsim: EACCES",
                   "uid 2000: create a file in /dev/input: EACCES",
                   "uid 1000 with group 1004: create a file in /dev/input: EACCES",
                   "uid 2000: mknod of uhid in /data/local/tmp: EPERM",
                   "uid 2000: signal 0 to pad-nodes: EPERM", "uid 2000: signal 0 to padsim: ok"):
        check(wanted in reach, wanted)
    check("fs.protected_hardlinks=1: mknod, chown 1000:1004, then link() without CAP_FOWNER: EPERM" in reach,
          "control: without CAP_FOWNER the link is refused, so the third capability is needed")
    check(of("log socket", r"^buffer=0 priority=5 tag=PacificPadSim text=simulated game controllers are enabled "
                           rf"on this image: padsim {digest}$"),
          "the notice reached the log socket that came up after the hook")

    # Every node the watcher saw.
    created = of("watcher", r"^create ")
    check(len(created) >= 20 and all(re.match(
        r'create event\d+ lstat=ok chr owner=1000:1004 mode=0660 dev=13:\d+ open=ok '
        r'id=[0-9a-f:]{14} phys="pacific-padsim/[0-3]" name=', line) for line in created),
        f"all {len(created)} nodes appeared as a device of 1000:1004 with mode 0660 and opened at the first try")
    deleted = of("watcher", r"^delete ")
    check(len(deleted) == len(created) and not of("watcher", "never-opened"),
          "every node was removed again")
    check(all("events=some" in line for line in of("watcher", r"^delete ", "the pad is disconnected")),
          "input of the played pad arrived through the published node")
    published = of("hook", r"^pad-nodes publish ")
    removed = of("hook", r"^pad-nodes remove ")
    check(len(published) == len(created) and len(removed) == len(created) and
          all(line.endswith("errno=0") for line in removed), "pad-nodes logged each node once in, once out")
    listed = of("rig", r"^  /dev/input/event\d+ ")
    check(listed and all(re.search(r" chr 0660 1000:1004 dev=13:\d+$", line) for line in listed),
          "every listing of /dev/input shows only such nodes")
    check(not of("rig", r"^  /dev/\.padsim/"), "the staging directory was empty at every listing")
    opens = [re.sub(r"/dev/input/event\d+", "the node", line) for line in of("rig", r"open /dev/input/event\d+: ")]
    check(opens == ["uid 2000: open the node: EACCES", "uid 1000 without group 1004: open the node: ok",
                    "uid 9999 with group 1004: open the node: ok", "uid 9999 without it: open the node: EACCES"],
          "the node opens for the owner and for the group, and for no one else")

    log = [line.split(" ", 4)[4] for line in of("rig", r"^pad-log: ", "one pad: xbox-bt")]
    check(any(line.startswith("connect id=045e:0b13 ") for line in log) and
          [line for line in log if line in ("open", "close")] == ["open"],
          "pad-log has the connect line, and one open for the four opens of the node by then: "
          "that line comes from inside the kernel and does not tell who reads the node")

    # The replug.
    first = of("hook", r"^pad-nodes publish ", "one pad: xbox-bt")
    again = of("hook", r"^pad-nodes publish ", "the same pad again")
    pattern = r"pad-nodes publish (event\d+) (input\d+) dev=(\S+) id=045e:0b13 "
    one, two = (re.match(pattern, lines[0]) if len(lines) == 1 else None for lines in (first, again))
    check(one and two and one.group(1) == two.group(1) and one.group(3) == two.group(3) and
          one.group(2) != two.group(2),
          "the pad came back with the same event number and device number and another input device" +
          (f" ({one.group(1)}: {one.group(2)}, then {two.group(2)})" if one and two else ""))
    check(len(of("watcher", r"^delete ", "the pad is disconnected")) == 1 and
          len(of("watcher", r"^create ", "the same pad again")) == 1,
          "the watcher saw the removal and the new creation")
    check(len(of("watcher", r"^create .*054c:05c4", "two pads")) == 3 and
          len(of("watcher", r"^create .*054c:0ce6", "two pads")) == 1,
          "a DualShock 4 under hid-sony gave three nodes, a DualSense one")
    check(len(of("watcher", r"^create .*045e:0b12", "the uinput pads")) == 1 and
          len(of("watcher", r"^create .*28de:1302", "the uinput pads")) == 2,
          "the uinput pads were shown: one node and two")
    # The three nodes of the step before go in this step too.
    check(len(of("watcher", r"^create ", "all four uhid descriptors")) == 8 and
          len(of("watcher", r"^delete ", "all four uhid descriptors")) == 3 + 8,
          "four uhid pads at once: eight nodes in, eight out")

    # Other devices.
    title = "devices that are not the pad player's"
    check(len(of("rig", r"rig: uinput device .*: created$", title)) == 3 and
          len(of("rig", r"^kernel: 2 event devices$", title)) == 3 and
          not of("watcher", "", title) and not of("hook", "", title) and
          not of("rig", r"^  /dev/input/", title),
          "three devices of another creator were in the kernel and never in /dev/input")

    # One number, another device.
    title = "one event number, another device"
    hook = of("hook", "", title)
    seen = of("watcher", "", title)
    swap = re.match(r"pad-nodes remove (event\d+) (input\d+) replaced errno=0$", hook[1]) if len(hook) == 4 else None
    check(swap and re.match(rf"pad-nodes publish {swap.group(1)} input\d+ ", hook[2]) and
          swap.group(2) not in hook[2] and hook[3].endswith(" gone errno=0"),
          "pad-nodes saw the other device behind the same number and replaced the node")
    kinds = [line.split()[0] + (' "second"' if 'name="second"' in line else ' "first"' if 'name="first"' in line else "")
             for line in seen]
    check(kinds == ['create "first"', "gone", "delete", 'create "second"', "gone", "delete"],
          "the watcher lost the first device, then got the removal of its node and the creation of the second")

    # The stop.
    title = "the stop order"
    check("uid 2000: SIGTERM to padsim: ok" in of("rig", "", title) and
          "a child of the loader ended: yes status=0x0000" in of("rig", "", title),
          "uid 2000 stopped the pad player with SIGTERM; it exited with status 0")
    log = of("rig", r"^pad-log: ", title)
    check(len(log) == 2 and log[0].endswith(" mode settle=200 line=off") and log[1].endswith(" exit signal=15"),
          "pad-log ends with the mode line of off and the exit line")
    check("process padsim: none" in of("rig", "", title) and
          "pool descriptors held in all: 0" in of("rig", "", title) and
          "pad-nodes State: alive" in of("rig", "", title),
          "afterwards nothing holds the pool; pad-nodes stays")
    title = "after the stop"
    check(of("rig", r"mode line: not seen within 3 s", title) and "kernel: 1 event devices" in of("rig", "", title) and
          not of("watcher", "", title), "a mode written after the stop creates nothing")

    for title, lines in steps:
        print("== " + title)
        for writer, text in lines:
            text = re.sub(r"\bpid=\d+", "pid=N", text)
            text = text.replace(digest, "<padsim>").replace(files, "<input files>")
            text = re.sub(r"^(Linux version \S+).*", r"\1", text)
            # Lines of the timeline keep their time; the kernel's own do not.
            if text.startswith("pad-log: ") and text.split()[4] not in ("mode", "connect", "mark", "disconnect"):
                text = re.sub(r"^pad-log: \d+ ", "pad-log: * ", text)
            print(f"  {writer + ':':<11} {text}" if writer != "rig" else "  " + text)
    print("== checks")
    for line in checks:
        print("  " + line)
    return 1 if any(line.startswith("FAIL") for line in checks) else 0


if __name__ == "__main__":
    sys.exit(main())
