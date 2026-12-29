#!/usr/bin/env python3
"""Tests of the built padsim programs. build.sh runs this after the C unit
tests. Nothing here needs /dev/uhid or /dev/uinput: the byte streams come
from --dump, and the live test hands padsim socket pairs in their place.

What each part compares against:
  the report descriptors of the CTS register files, through hidwalk.py;
  the report bytes of the CTS test files;
  zlib's CRC-32;
  byte offsets written down here from the kernel sources named in
  devices/*.h, a second time and apart from the C tables.
"""
import os
import pathlib
import re
import shutil
import signal
import socket
import struct
import subprocess
import sys
import tempfile
import time
import zlib

HERE = pathlib.Path(__file__).resolve().parent
ROOT = HERE.parent
# The tests leave nothing in the source directories.
sys.dont_write_bytecode = True
sys.path[:0] = [str(HERE), str(ROOT / "descriptors")]
import gen  # noqa: E402
import hidwalk  # noqa: E402

HOST = ROOT / "build" / "padsim-host"
ARM64 = ROOT / "build" / "padsim"
CTS = ROOT / "build" / "cts"

# linux/uhid.h, enum uhid_event_type
LEGACY_CREATE, DESTROY, START, STOP, OPEN, CLOSE, OUTPUT, LEGACY_OUTPUT, LEGACY_INPUT = range(9)
GET_REPORT, GET_REPORT_REPLY, CREATE2, INPUT2, SET_REPORT, SET_REPORT_REPLY = range(9, 15)
EV_SYN, EV_KEY, EV_ABS, EV_MSC, EV_FF = 0, 1, 3, 4, 0x15

UHID_DEVICES = ["ds4-bt", "ds4v2-bt", "ds4-usb", "dualsense-bt", "edge-bt", "dualsense-usb",
                "xbox-bt", "xboxone-bt"]
CLONES = ["xbox-usb", "steam-usb"]
# The feature request after which a Bluetooth pad sends its long report.
WAKE = {"ds4-bt": 0x05, "ds4v2-bt": 0x05, "dualsense-bt": 0x05, "edge-bt": 0x05}

notes = []


def check(condition, message):
    if not condition:
        raise AssertionError(message)


class Dump:
    """A parsed --dump: log lines, writes and ioctls in order."""

    def __init__(self, text):
        self.text = text
        self.log, self.writes, self.ioctls, self.requests = [], [], [], []
        for line in text.splitlines():
            kind, rest = line[0], line[2:]
            if kind == "L":
                ms, slot, device, event, *fields = rest.split(" ")
                self.log.append((int(ms), slot, device, event, " ".join(fields)))
            elif kind == "W":
                ms, slot, channel, data = rest.split(" ")
                self.writes.append((int(ms), int(slot), channel, bytes.fromhex(data)))
            elif kind == "I":
                ms, slot, channel, name, value = rest.split(" ", 4)
                self.ioctls.append((int(ms), int(slot), channel, name, value))
            elif kind == "R":
                self.requests.append(rest)
            else:
                raise AssertionError(f"unknown dump line: {line[:60]}")

    def events(self, slot=0):
        """uhid writes of one slot as (ms, type, payload)."""
        return [(ms, struct.unpack_from("<I", data)[0], data[4:])
                for ms, s, channel, data in self.writes if s == slot and channel == "uhid"]

    def reports(self, slot=0):
        """Input reports of one slot as (ms, bytes)."""
        out = []
        for ms, kind, payload in self.events(slot):
            if kind == INPUT2:
                size = struct.unpack_from("<H", payload)[0]
                check(len(payload) == 2 + size, "input2 size field")
                out.append((ms, payload[2:]))
        return out

    def lines(self, event, slot="0"):
        return [(ms, fields) for ms, s, _, name, fields in self.log if name == event and s == slot]


_dumps = {}


def dump(mode, get=None, binary=HOST, ms=None):
    key = (mode, get, str(binary), ms)
    if key not in _dumps:
        command = [str(binary), "--dump", mode]
        if binary == ARM64:
            command.insert(0, shutil.which("qemu-aarch64"))
        if get is not None:
            command += ["--get", ",".join(f"0x{i:02x}" for i in get)]
        if ms is not None:
            command += ["--ms", str(ms)]
        done = subprocess.run(command, capture_output=True, text=True)
        check(done.returncode == 0, f"{command}: exit {done.returncode}: {done.stderr}")
        _dumps[key] = Dump(done.stdout)
    return _dumps[key]


def wake_of(device):
    return (WAKE[device],) if device in WAKE else None


# ---------------------------------------------------------------- static

def test_static():
    sources = sorted(ROOT.glob("*.c")) + sorted(ROOT.glob("*.h")) + sorted(ROOT.glob("devices/*.h"))
    check(len(sources) >= 12, "sources not found")
    legacy = re.compile(r"\bUHID_(CREATE|INPUT|OUTPUT_EV|FEATURE|FEATURE_ANSWER)\b")
    for path in sources:
        text = path.read_text()
        check(not legacy.search(text), f"{path.name}: legacy uhid request")
        check("UHID_CREATE2" in text or path.name != "uhid.c", "uhid.c must use UHID_CREATE2")
        # padsim never opens a device node, and never declares force feedback.
        for word in ("/dev/uhid", "/dev/uinput", "/dev/input", "UI_SET_FFBIT", "EV_FF"):
            check(word not in text, f"{path.name}: {word}")
    for binary in (HOST, ARM64):
        if binary.exists():
            blob = binary.read_bytes()
            for word in (b"/dev/uhid", b"/dev/uinput", b"/dev/input"):
                check(word not in blob, f"{binary.name} contains {word}")
    listed = subprocess.run([str(HOST), "--list"], capture_output=True, text=True).stdout.split()
    check(listed == UHID_DEVICES + CLONES, f"--list: {listed}")
    check(subprocess.run([str(HOST)], capture_output=True).returncode == 2, "usage exit code")
    bad = subprocess.run([str(HOST), "--dump", "nonsense"], capture_output=True, text=True)
    check(bad.returncode == 1 and "bad-mode reason=device" in bad.stdout, "bad dump mode")
    # Pad Check keeps one flag for the kind of pad it shows. A device it
    # turns away must not change that flag, so the test comes first.
    java = (ROOT.parent / "padcheck" / "MainActivity.java").read_text()
    body = java[java.index("private boolean accept(InputDevice d)"):]
    body = body[:body.index("\n    }\n")]
    refused, stored = body.find("return false;", body.index("known(d)")), body.find("bridge = ")
    check(0 < refused < stored and body.count("bridge = ") == 1,
          "Pad Check stores the kind of a device before it has accepted it")


# ------------------------------------------------ key layouts and key maps

STEAM_KEYS = {
    304: "BUTTON_A", 305: "BUTTON_B", 307: "BUTTON_X", 308: "BUTTON_Y",
    310: "BUTTON_L1", 311: "BUTTON_R1", 312: "BUTTON_L2", 313: "BUTTON_R2",
    314: "BUTTON_SELECT", 315: "BUTTON_START", 316: "BUTTON_MODE",
    317: "BUTTON_THUMBL", 318: "BUTTON_THUMBR",
    544: "DPAD_UP", 545: "DPAD_DOWN", 546: "DPAD_LEFT", 547: "DPAD_RIGHT",
    548: "BUTTON_C", 549: "BUTTON_Z", 550: "BUTTON_1", 551: "BUTTON_2",
    294: "BUTTON_3", 289: "BUTTON_4", 290: "BUTTON_5",
}
STEAM_AXES = {0x00: "X", 0x01: "Y", 0x03: "RX", 0x04: "RY", 0x15: "LTRIGGER", 0x14: "RTRIGGER",
              0x10: "GENERIC_1", 0x11: "GENERIC_2", 0x12: "GENERIC_3", 0x13: "GENERIC_4"}
STEAM_SENSORS = {0: ("ACCELEROMETER", "X"), 1: ("ACCELEROMETER", "Y"), 2: ("ACCELEROMETER", "Z"),
                 3: ("GYROSCOPE", "X"), 4: ("GYROSCOPE", "Y"), 5: ("GYROSCOPE", "Z")}


def parse_layout(path):
    keys, axes, sensors = {}, {}, {}
    for line in path.read_text().splitlines():
        words = line.split("#")[0].split()
        if not words:
            continue
        code = int(words[1], 0)
        table = {"key": keys, "axis": axes, "sensor": sensors}[words[0]]
        check(code not in table, f"{path.name}: {words[0]} {code} twice")
        check(len(words) == (4 if words[0] == "sensor" else 3), f"{path.name}: {line}")
        table[code] = tuple(words[2:]) if words[0] == "sensor" else words[2]
    return keys, axes, sensors


def test_layout_files():
    first = ROOT / "keylayout" / "Vendor_28de_Product_1302.kl"
    names = sorted(p.name for p in (ROOT / "keylayout").iterdir())
    check(names == [f"Vendor_28de_Product_{p}.kl" for p in (1302, 1303, 1304, 1305)], names)
    for name in names:
        check((ROOT / "keylayout" / name).read_bytes() == first.read_bytes(), f"{name} differs")
    keys, axes, sensors = parse_layout(first)
    check(keys == STEAM_KEYS and axes == STEAM_AXES and sensors == STEAM_SENSORS,
          "Steam key layout is not the design's")

    # Every code the clone declares has a line, and no line is left over.
    steam = dump("steam-usb:hold")
    declared = {(c, n): set() for c in ("uinput0", "uinput1") for n in ("KEY", "ABS")}
    for _, _, channel, name, value in steam.ioctls:
        if name in ("UI_SET_KEYBIT", "UI_SET_ABSBIT"):
            declared[channel, name[7:10]].add(int(value))
    check(declared["uinput0", "KEY"] == set(keys), "keys of the clone and of the layout differ")
    check(declared["uinput0", "ABS"] == set(axes), "axes of the clone and of the layout differ")
    check(declared["uinput1", "ABS"] == set(sensors) and not declared["uinput1", "KEY"],
          "sensor axes of the clone and of the layout differ")

    # The key character maps: one per simulated id, all the same, with a
    # type line and without a single fallback.
    ids = set()
    for device in UHID_DEVICES + CLONES:
        fields = dump(f"{device}:hold").lines("connect")[0][1]
        vendor, product = re.search(r"id=(\w{4}):(\w{4})", fields).groups()
        ids.add(f"Vendor_{vendor}_Product_{product}.kcm")
    maps = sorted(p.name for p in (ROOT / "keychars").iterdir())
    check(maps == sorted(ids), f"key character maps {maps} for ids {sorted(ids)}")
    reference = (ROOT / "keychars" / maps[0]).read_bytes()
    statements = [line.split("#")[0].strip() for line in reference.decode().splitlines()]
    statements = [s for s in statements if s]
    check(statements[0] == "type FULL", "key character map type")
    entries = re.findall(r"key (\w+) \{\s+base:\s+none\s+\}", "\n".join(statements))
    check(len(entries) == 20 and len(set(entries)) == 20, "key character map entries")
    check("\n".join(statements).count("key ") == 20 and "fallback" not in " ".join(statements),
          "key character map has other statements")
    # Every controller key the layouts can produce is listed.
    produced = {v for v in STEAM_KEYS.values() if v.startswith("BUTTON_")}
    check(produced <= set(entries), "key character map misses a key")
    for name in maps:
        check((ROOT / "keychars" / name).read_bytes() == reference, f"{name} differs")


# ------------------------------------------------------------ uhid create

def parse_create(payload):
    name, phys, uniq = (payload[a:b].split(b"\0")[0].decode() for a, b in
                        ((0, 128), (128, 192), (192, 256)))
    size, bus, vendor, product, version, country = struct.unpack_from("<HHIIII", payload, 256)
    return dict(name=name, phys=phys, uniq=uniq, bus=bus, vendor=vendor, product=product,
                version=version, country=country, descriptor=payload[276:276 + size],
                extra=len(payload) - 276 - size)


def test_create():
    buses = {"usb": 3, "bluetooth": 5}
    for device in UHID_DEVICES:
        register = gen.register(CTS, device)
        events = dump(f"{device}:hold").events()
        check(events[0][1] == CREATE2 and events[-1][1] == DESTROY, f"{device}: first and last")
        check(len(events[-1][2]) == 0, f"{device}: destroy carries data")
        kinds = {kind for _, kind, _ in events}
        check(kinds == {CREATE2, INPUT2, DESTROY}, f"{device}: event types {kinds}")
        made = parse_create(events[0][2])
        check(made["descriptor"] == bytes(register["descriptor"]) and made["extra"] == 0,
              f"{device}: descriptor is not the CTS one")
        check((made["vendor"], made["product"], made["bus"]) ==
              (register["vid"], register["pid"], buses[register["bus"]]), f"{device}: ids")
        check(made["name"].endswith(" (sim)") and made["phys"] == "pacific-padsim/0",
              f"{device}: name or phys")
        check(made["uniq"] == ("02:50:53:49:4d:00" if made["bus"] == 5 else ""), f"{device}: uniq")
        check(made["country"] == 0, f"{device}: country")
        real = parse_create(dump(f"{device}:hold:realname").events()[0][2])
        check(real["name"] + " (sim)" == made["name"], f"{device}: realname")
    # hid-sony ORs 0x8000 into the version; Android's driver-view layouts
    # exist for 0x8000, 0x8100 and 0x8111 only.
    versions = {d: parse_create(dump(f"{d}:hold").events()[0][2])["version"] for d in UHID_DEVICES}
    check(versions["ds4-bt"] == 0 and versions["ds4v2-bt"] == 0 and versions["ds4-usb"] == 0x100,
          f"DualShock 4 versions {versions}")
    # Each slot is its own device.
    four = dump("ds4-bt:hold ds4-bt:hold xbox-usb:hold dualsense-bt:hold")
    for slot in (0, 1, 3):
        made = parse_create(four.events(slot)[0][2])
        check(made["phys"] == f"pacific-padsim/{slot}" and made["uniq"].endswith(f":0{slot}"),
              f"slot {slot}")
    check(("UI_SET_PHYS", "pacific-padsim/2") in
          {(name, value) for _, slot, _, name, value in four.ioctls if slot == 2}, "clone phys")


# ------------------------------------------- reports through the walker

GD, BTN, SIM, CONSUMER = 0x10000, 0x90000, 0x20000, 0xC0000
SONY_USAGES = {
    "lx": GD | 0x30, "ly": GD | 0x31, "rx": GD | 0x32, "ry": GD | 0x35,
    "lt": GD | 0x33, "rt": GD | 0x34, "hat": GD | 0x39,
    "west": BTN | 1, "south": BTN | 2, "east": BTN | 3, "north": BTN | 4,
    "l1": BTN | 5, "r1": BTN | 6, "l2": BTN | 7, "r2": BTN | 8, "select": BTN | 9,
    "start": BTN | 10, "l3": BTN | 11, "r3": BTN | 12, "system": BTN | 13, "pad": BTN | 14,
    "mute": BTN | 15,
}
XBOX_USAGES = {
    "lx": GD | 0x30, "ly": GD | 0x31, "rx": GD | 0x32, "ry": GD | 0x35,
    "lt": SIM | 0xC5, "rt": SIM | 0xC4, "hat": GD | 0x39,
    "south": BTN | 1, "east": BTN | 2, "west": BTN | 4, "north": BTN | 5,
    "l1": BTN | 7, "r1": BTN | 8, "start": BTN | 12, "l3": BTN | 14, "r3": BTN | 15,
}
USAGES = {
    "ds4-bt": SONY_USAGES, "ds4v2-bt": SONY_USAGES, "ds4-usb": SONY_USAGES,
    "dualsense-bt": SONY_USAGES, "edge-bt": SONY_USAGES, "dualsense-usb": SONY_USAGES,
    "xbox-bt": dict(XBOX_USAGES, select=BTN | 11, system=BTN | 13, share=CONSUMER | 0xB2),
    "xboxone-bt": dict(XBOX_USAGES, select=CONSUMER | 0x224),
}
BUTTONS = ["south", "east", "west", "north", "l1", "r1", "l2", "r2", "select", "start", "l3",
           "r3", "system", "pad", "share", "mute"]


def decoded(device, options=""):
    """The short reports of a full timeline as (ms, {name: value})."""
    fields = hidwalk.walk(gen.register(CTS, device)["descriptor"])
    names = USAGES[device]
    present = {f.usage for f in fields if f.kind == hidwalk.INPUT and f.report == 1}
    out = []
    data = dump(f"{device}:full{options}")
    for ms, report in data.reports():
        check(len(report) == hidwalk.report_bytes(fields, hidwalk.INPUT, report[0]),
              f"{device}: report 0x{report[0]:02x} has {len(report)} bytes")
        if report[0] != 1:
            continue
        values = hidwalk.decode(fields, report)
        out.append((ms, {name: values[usage] for name, usage in names.items()
                         if usage in present}))
    return data, fields, out


def test_walker():
    for device in UHID_DEVICES:
        for options in ("", ":sys,click"):
            data, fields, reports = decoded(device, options)
            sony = USAGES[device] is SONY_USAGES
            first = reports[0][1]
            width = next(f.size for f in fields if f.usage == GD | 0x30 and f.report == 1)
            centre, top = 1 << (width - 1), (1 << width) - 1
            trigger_top = (1 << next(f.size for f in fields
                                     if f.usage == USAGES[device]["lt"] and f.report == 1)) - 1
            null_hat = 8 if sony else 0
            marks = data.lines("mark")
            presses = [(ms, f.split()[0]) for ms, f in data.lines("press") if "skipped" not in f]
            skipped = [f.split()[0] for ms, f in data.lines("press") if "skipped" in f]

            def phase_of(ms):
                return [name for at, name in marks if at <= ms][-1]

            # 250 reports a second, all the way.
            times = [ms for ms, _ in reports]
            check(times[:3] == [0, 4, 8] and len(reports) == 4625, f"{device}: {len(reports)}")
            check([m for m in marks] == [
                (0, "idle"), (1000, "gesture"), (1200, "stick-left"), (2700, "stick-right"),
                (4200, "dpad"), (5800, "trigger-left"), (6800, "trigger-right"),
                (7800, "buttons"), (11000, "touch1"), (12000, "touch2"), (13000, "yaw"),
                (14000, "pitch"), (15000, "roll"), (16000, "idle"), (19000, "idle"),
                (19200, "gesture"), (19400, "idle")], f"{device}: marks {marks}")
            check([ms for ms, _ in data.lines("connect")] == [0, 19000] and
                  [ms for ms, _ in data.lines("disconnect")] == [17000, 20500],
                  f"{device}: connect and disconnect times")
            check(not [ms for ms in times if 17000 <= ms < 19000], f"{device}: reports while off")

            rest = dict(first)
            check(rest["lx"] == rest["ly"] == rest["rx"] == rest["ry"] == centre and
                  rest["lt"] == rest["rt"] == 0 and rest["hat"] == null_hat and
                  not any(rest.get(b) for b in BUTTONS), f"{device}: rest {rest}")

            pressed_in_buttons = set()
            hats, left, right = [], [], []
            for ms, values in reports:
                phase = phase_of(ms)
                down = {b for b in BUTTONS if values.get(b)}
                held = {name for at, name in presses if at <= ms < at + 150}
                if device == "xboxone-bt":
                    held.discard("system")  # travels in report 2, checked below
                if phase == "gesture":
                    start = max(at for at, name in marks if name == "gesture" and at <= ms)
                    check(down == ({"south"} if ms < start + 100 else set()), f"{device}: gesture")
                elif phase == "buttons":
                    check(down == held, f"{device} {ms}: down {down}, log says {held}")
                    pressed_in_buttons |= down
                elif phase in ("trigger-left", "trigger-right"):
                    side = "lt" if phase == "trigger-left" else "rt"
                    other = "rt" if side == "lt" else "lt"
                    check(values[other] == 0, f"{device}: other trigger")
                    digital = {"lt": "l2", "rt": "r2"}[side]
                    if sony:
                        check(down <= {digital} and (digital in down or values[side] == 0),
                              f"{device}: digital trigger {down} at {values[side]}")
                    else:
                        check(not down, f"{device}: trigger sets a button")
                    (left if side == "lt" else right).append(values[side])
                else:
                    check(not down, f"{device} {ms} {phase}: buttons {down}")
                if phase not in ("trigger-left", "trigger-right"):
                    check(values["lt"] == values["rt"] == 0, f"{device}: trigger outside phase")
                if phase == "dpad":
                    hats.append(values["hat"])
                else:
                    check(values["hat"] == null_hat, f"{device}: hat outside phase")
                if phase == "stick-left":
                    left_stick, still = (values["lx"], values["ly"]), (values["rx"], values["ry"])
                elif phase == "stick-right":
                    left_stick, still = (values["rx"], values["ry"]), (values["lx"], values["ly"])
                else:
                    left_stick = None
                    still = (values["lx"], values["ly"], values["rx"], values["ry"])
                check(set(still) == {centre}, f"{device} {ms}: stick off centre in {phase}")
                if left_stick:
                    radius = ((left_stick[0] - centre) ** 2 + (left_stick[1] - centre) ** 2) ** 0.5
                    check(abs(radius - centre) <= centre * 0.012 + 1.5, f"{device}: radius {radius}")

            # The circle starts at the top and turns clockwise.
            by_ms = dict(reports)
            for base, x, y in ((1200, "lx", "ly"), (2700, "rx", "ry")):
                check((by_ms[base][x], by_ms[base][y]) == (centre, 0), f"{device}: up")
                check((by_ms[base + 376][x], by_ms[base + 376][y]) == (top, centre), f"{device}: right")
                check((by_ms[base + 752][x], by_ms[base + 752][y]) == (centre, top), f"{device}: down")
                check((by_ms[base + 1128][x], by_ms[base + 1128][y]) == (0, centre), f"{device}: left")
            order = list(range(8)) if sony else list(range(1, 9))
            check(hats == [h for h in order for _ in range(50)], f"{device}: hat order")
            for ramp in (left, right):
                peak = ramp.index(max(ramp))
                check(max(ramp) == trigger_top and ramp[0] == 0 and peak == 125 and
                      ramp[:peak + 1] == sorted(ramp[:peak + 1]) and
                      ramp[peak:] == sorted(ramp[peak:], reverse=True), f"{device}: trigger ramp")

            # What the buttons phase pressed, against what the short report can carry.
            want = ["east", "west", "north", "l1", "r1", "l3", "r3", "select", "start"]
            if device == "xbox-bt":
                want.append("share")
            if options and device != "xboxone-bt":
                want.append("system")
            if options and sony:
                want.append("pad")
            if device == "dualsense-usb":
                want.insert(9, "mute")
            check([name for _, name in presses if name != "system" or device != "xboxone-bt"] == want,
                  f"{device}{options}: pressed {presses}")
            check(pressed_in_buttons == set(want), f"{device}{options}: seen {pressed_in_buttons}")
            long_only = {"dualsense-bt": ["mute"], "edge-bt": ["mute", "fn1", "fn2", "paddle-l",
                                                               "paddle-r"]}.get(device, [])
            check(skipped == long_only, f"{device}: skipped {skipped}")

            # The Xbox One S sends its Xbox button in a report of its own.
            system_reports = [(ms, r) for ms, r in data.reports() if r[0] == 2]
            if device == "xboxone-bt" and options:
                at = [ms for ms, name in presses if name == "system"][0]
                check(system_reports == [(at, b"\x02\x01"), (at + 152, b"\x02\x00")],
                      f"system reports {system_reports}")
            else:
                check(not system_reports, f"{device}: report 2 without the option")


# ------------------------------------------------- long reports, by offset

# Where things are in the long reports, from the kernel sources named in
# devices/*.h. `block` is the first stick byte.
# A DualShock 4 report has room for more than one touch frame of nine
# bytes (a clock byte and two contacts): three over USB from byte 34, four
# over Bluetooth from byte 36, with the number in use in the byte before.
# `frames` is that byte, `idle` the contacts of the frames not in use.
LONG = {
    "ds4-bt": dict(id=0x11, size=78, get=(5,), seed=0xA1, counter=(9, 0xFC), gyro=15, accel=21,
                   stamp=(12, 2), touch=(37, 41), touch_h=942, status=(32, 0x08), region=12,
                   frames=35, idle=(46, 50, 55, 59, 64, 68)),
    "ds4v2-bt": dict(id=0x11, size=78, get=(5,), seed=0xA1, counter=(9, 0xFC), gyro=15, accel=21,
                     stamp=(12, 2), touch=(37, 41), touch_h=942, status=(32, 0x08), region=12,
                     frames=35, idle=(46, 50, 55, 59, 64, 68)),
    "ds4-usb": dict(id=0x01, size=64, get=None, seed=None, counter=(7, 0xFC), gyro=13, accel=19,
                    stamp=(10, 2), touch=(35, 39), touch_h=942, status=(30, 0x18), region=10,
                    frames=33, idle=(44, 48, 53, 57)),
    "dualsense-bt": dict(id=0x31, size=78, get=(5,), seed=0xA1, counter=(8, 0xFF), gyro=17,
                         accel=23, stamp=(29, 4), touch=(34, 38), touch_h=1080, status=(54, 0x08),
                         region=13),
    "edge-bt": dict(id=0x31, size=78, get=(5,), seed=0xA1, counter=(8, 0xFF), gyro=17, accel=23,
                    stamp=(29, 4), touch=(34, 38), touch_h=1080, status=(54, 0x08), region=13),
    "dualsense-usb": dict(id=0x01, size=64, get=None, seed=None, counter=(7, 0xFF), gyro=16,
                          accel=22, stamp=(28, 4), touch=(33, 37), touch_h=1080,
                          status=(53, 0x18), region=12),
}


def s16(data, at):
    return struct.unpack_from("<h", data, at)[0]


def contact(data, at):
    """A Sony touch contact: id and lift bit, then two 12-bit coordinates."""
    return dict(down=not data[at] & 0x80, id=data[at] & 0x7F,
                x=data[at + 1] | (data[at + 2] & 0x0F) << 8,
                y=data[at + 2] >> 4 | data[at + 3] << 4)


def near(value, target, slack=2):
    return abs(value - target) <= slack


def test_long_reports():
    # The decoder above reads the CTS touch file as its expected events say.
    for test in gen.load(CTS / "sony_dualshock4_toucheventtests.json"):
        if test["name"] != "Touch center of touchpad":
            continue
        got = contact(raw(test["reports"][0]), 37)
        want = test["events"][0]["axes"]
        check(got["down"] and (got["x"], got["y"]) == (want["AXIS_X"], want["AXIS_Y"]),
              f"touch decoder against CTS: {got} {want}")
        check(not contact(raw(test["reports"][1]), 37)["down"], "CTS lift")

    for device, where in LONG.items():
        data = dump(f"{device}:full:sys,click", get=where["get"])
        reports = dict(data.reports())
        check(all(r[0] == where["id"] and len(r) == where["size"] for r in reports.values()),
              f"{device}: long report id or size")
        if where["get"]:
            check(data.lines("switch") == [(0, f"report=0x{where['id']:02x} size=78 after=0x05"),
                                           (19000, f"report=0x{where['id']:02x} size=78 after=0x05")],
                  f"{device}: switch lines {data.lines('switch')}")
        for ms, report in reports.items():
            if where["seed"]:
                crc = zlib.crc32(bytes([where["seed"]]) + report[:-4])
                check(report[-4:] == struct.pack("<I", crc), f"{device} {ms}: checksum")
        at, value = where["status"]
        check(reports[0][at] == value, f"{device}: battery byte")

        # Counter and sensor clock advance with every report.
        at, mask = where["counter"]
        shift = 2 if mask == 0xFC else 0
        counters = [(reports[ms][at] & mask) >> shift for ms in (0, 4, 8, 1000)]
        check(counters == [0, 1, 2, 250 % (64 if shift else 256)], f"{device}: counter {counters}")
        at, width = where["stamp"]
        stamps = [int.from_bytes(reports[ms][at:at + width], "little") for ms in (0, 4, 16000)]
        per_us = (3, 16) if width == 2 else (3, 1)
        check(stamps == [0, 4000 * per_us[0] // per_us[1],
                         16000000 * per_us[0] // per_us[1] % (1 << 8 * width)],
              f"{device}: sensor clock {stamps}")

        # Motion: 16 counts per degree per second, 8192 per g.
        gyro, accel = where["gyro"], where["accel"]
        check([s16(reports[500], accel + 2 * i) for i in range(3)] == [0, 8192, 0] and
              [s16(reports[500], gyro + 2 * i) for i in range(3)] == [0, 0, 0], f"{device}: rest")
        for ms, axis in ((13252, 1), (14252, 0), (15252, 2)):
            rates = [s16(reports[ms], gyro + 2 * i) for i in range(3)]
            check(all(near(rates[i], 1440 if i == axis else 0, 1) for i in range(3)),
                  f"{device} {ms}: {rates}")
            check(near(s16(reports[ms + 500], gyro + 2 * axis), -1440, 1), f"{device}: negative peak")
        lean = [s16(reports[14500], accel + 2 * i) for i in range(3)]
        check(lean[0] == 0 and near(lean[1], 7189, 20) and near(lean[2], 3927, 20), f"lean {lean}")
        logged = [fields for ms, fields in data.lines("gyro") if ms == 13252]
        check(logged == ["x=0 y=1439 z=0"], f"{device}: gyro log {data.lines('gyro')}")

        # Touch: one finger right then up, then two fingers apart and back.
        first, second = where["touch"]
        height = where["touch_h"] - 1
        check(not contact(reports[10996], first)["down"], f"{device}: touch before the phase")
        one = contact(reports[11000], first)
        check(one["down"] and near(one["x"], 191) and near(one["y"], height // 2), f"{one}")
        one = contact(reports[11480], first)
        check(near(one["x"], 1727) and near(one["y"], height // 2), f"{device}: corner {one}")
        one = contact(reports[11956], first)
        check(one["down"] and near(one["x"], 1727) and near(one["y"], height // 10, 6), f"{one}")
        check(not contact(reports[11960], first)["down"] and
              not contact(reports[11000], second)["down"], f"{device}: lift")
        a, b = contact(reports[12480], first), contact(reports[12480], second)
        check(a["down"] and b["down"] and a["id"] != b["id"] and a["id"] != one["id"] and
              near(a["x"], 479) and near(b["x"], 1439) and near(a["y"], height // 2),
              f"{device}: two fingers {a} {b}")
        a, b = contact(reports[12000], first), contact(reports[12000], second)
        check(near(a["x"], 959) and near(b["x"], 959), f"{device}: two fingers start {a} {b}")
        check(not contact(reports[12960], first)["down"] and
              not contact(reports[12960], second)["down"], f"{device}: second lift")
        logged = dict(data.lines("touch"))
        check(re.fullmatch(r"1 id=1 x=\d+ y=\d+", logged[11252]) and len(data.lines("touch")) == 3,
              f"{device}: touch log {data.lines('touch')}")
        # One frame in use; the contacts of the others read "lifted" at
        # every moment, also while the first frame has two fingers down.
        if "frames" in where:
            for ms in (0, 11000, 12480, 16000, 19400):
                check(reports[ms][where["frames"]] == 1, f"{device} {ms}: touch frames in use")
                for at in where["idle"]:
                    check(reports[ms][at:at + 4] == b"\x80\0\0\0", f"{device} {ms}: idle frame {at}")

        # Buttons that only the long report has.
        presses = [f.split()[0] for _, f in data.lines("press")]
        extra = {"dualsense-bt": ["mute"], "dualsense-usb": ["mute"],
                 "edge-bt": ["mute", "fn1", "fn2", "paddle-l", "paddle-r"]}.get(device, [])
        check(presses == ["east", "west", "north", "l1", "r1", "l3", "r3", "select", "start",
                          *extra, "system", "pad"], f"{device}: long presses {presses}")
        check(not [f for _, f in data.lines("press") if "skipped" in f], f"{device}: skipped")
        if device == "edge-bt":
            block = 2
            for name, bit in (("fn1", 4), ("fn2", 5), ("paddle-l", 6), ("paddle-r", 7)):
                at = [ms for ms, f in data.lines("press") if f == name][0]
                check(reports[at][block + 9] == 1 << bit, f"edge {name}")

    # A Bluetooth DualShock 4 has two calibration reports and starts its
    # long report after either: 0x02, which the 4.4 driver names for it,
    # as after 0x05, which that driver asks.
    for device in ("ds4-bt", "ds4v2-bt"):
        data = dump(f"{device}:hold", get=(0x02,), ms=40)
        check(data.lines("get-report") == [(0, "id=0x02 type=feature reply=37")] and
              data.lines("switch") == [(0, "report=0x11 size=78 after=0x02")],
              f"{device}: 0x02 {data.lines('get-report')} {data.lines('switch')}")
        check(data.reports() and {(r[0], len(r)) for _, r in data.reports()} == {(0x11, 78)},
              f"{device}: reports after feature 0x02")
        check(dict(data.reports()) == dict(dump(f"{device}:hold", get=(0x05,), ms=40).reports()),
              f"{device}: the long report depends on which request started it")
    # The other ids it answers do not.
    check({r[0] for _, r in dump("ds4-bt:hold", get=(0xA3,), ms=40).reports()} == {0x01},
          "DualShock 4 switched on the firmware request")

    # Without the request the Bluetooth pads stay on the short report, and
    # the log says what was not sent.
    for device in ("ds4-bt", "dualsense-bt", "edge-bt"):
        data = dump(f"{device}:full")
        check({r[0] for _, r in data.reports()} == {0x01} and not data.lines("switch"), device)
        check([f for _, f in data.lines("touch")] == ["unsent report=0x01"] * 2 and
              [f for _, f in data.lines("motion")] == ["unsent report=0x01"] * 3 and
              not data.lines("gyro"), f"{device}: unsent lines")


def test_features():
    # (device, id, size, checksum seed). Sizes are also the descriptor's.
    cases = [("ds4-bt", 0x05, 41, 0xA3), ("ds4-bt", 0xA3, 49, None), ("ds4-usb", 0x02, 37, None),
             ("ds4-usb", 0xA3, 49, None), ("ds4-usb", 0x81, 7, None), ("ds4-usb", 0x12, 16, None),
             ("dualsense-bt", 0x05, 41, 0xA3), ("dualsense-bt", 0x09, 20, 0xA3),
             ("dualsense-bt", 0x20, 64, 0xA3), ("edge-bt", 0x05, 41, 0xA3),
             ("dualsense-usb", 0x05, 41, None), ("dualsense-usb", 0x09, 20, None),
             ("dualsense-usb", 0x20, 64, None)]
    for device, number, size, seed in cases:
        register = gen.register(CTS, device)
        fields = hidwalk.walk(register["descriptor"])
        check(hidwalk.report_bytes(fields, hidwalk.FEATURE, number) == size, f"{device} {number:#x}")
        check(size in [len(r["data"]) for r in register["feature_reports"] if r["id"] == number],
              f"{device}: CTS answers 0x{number:02x} with another size")
        data = dump(f"{device}:hold", get=(number,))
        replies = [p for _, kind, p in data.events() if kind == GET_REPORT_REPLY]
        check(len(replies) == 1, f"{device}: replies")
        request, error, length = struct.unpack_from("<IHH", replies[0])
        body = replies[0][8:]
        check((request, error, length) == (1, 0, size) and len(body) == size and body[0] == number,
              f"{device} 0x{number:02x}: reply header")
        if seed:
            check(body[-4:] == struct.pack("<I", zlib.crc32(bytes([seed]) + body[:-4])),
                  f"{device} 0x{number:02x}: checksum")
        check(data.lines("get-report") == [(0, f"id=0x{number:02x} type=feature reply={size}")],
              f"{device}: log {data.lines('get-report')}")
    # The address a USB DualShock 4 reports is the one a Bluetooth pad in
    # the same slot carries as text, last octet first.
    body = [p for _, k, p in dump("ds4-usb:hold", get=(0x81,)).events() if k == GET_REPORT_REPLY][0][8:]
    check(bytes(reversed(body[1:7])).hex(":") == "02:50:53:49:4d:00", f"address {body.hex()}")
    # An id without a table is refused at once, and nothing switches.
    data = dump("ds4-bt:hold", get=(0x77,))
    reply = [p for _, kind, p in data.events() if kind == GET_REPORT_REPLY][0]
    check(struct.unpack_from("<IHH", reply) == (1, 5, 0) and len(reply) == 8, "unknown id reply")
    check(data.lines("get-report") == [(0, "id=0x77 type=feature reply=error")] and
          {r[0] for _, r in data.reports()} == {0x01}, "unknown id")
    # A DualSense starts its long report on 0x05 alone. (The DualShock 4,
    # which has two such requests, is in test_long_reports.)
    check({r[0] for _, r in dump("dualsense-bt:hold", get=(0x09, 0x20)).reports()} == {0x01},
          "DualSense switched on another request")
    # Feature 0x02 of a Bluetooth DualShock 4: the size its own descriptor
    # declares, no checksum, and the body a USB pad gives. The CTS has no
    # answer for it on this transport to compare with.
    for device in ("ds4-bt", "ds4v2-bt"):
        register = gen.register(CTS, device)
        size = hidwalk.report_bytes(hidwalk.walk(register["descriptor"]), hidwalk.FEATURE, 0x02)
        reply = [p for _, k, p in dump(f"{device}:hold", get=(0x02,), ms=40).events()
                 if k == GET_REPORT_REPLY][0]
        usb = [p for _, k, p in dump("ds4-usb:hold", get=(0x02,), ms=40).events()
               if k == GET_REPORT_REPLY][0]
        check(size == 37 and struct.unpack_from("<IHH", reply) == (1, 0, 37) and reply == usb,
              f"{device}: feature 0x02 answer")
        check(0x02 not in [r["id"] for r in register["feature_reports"]], "the CTS answers 0x02 now")


# --------------------------------------------------- against the CTS tests

KEY_NAMES = {
    "BUTTON_A": "south", "BUTTON_B": "east", "BUTTON_X": "west", "BUTTON_Y": "north",
    "BUTTON_L1": "l1", "BUTTON_R1": "r1", "BUTTON_L2": "l2", "BUTTON_R2": "r2",
    "BUTTON_THUMBL": "l3", "BUTTON_THUMBR": "r3", "BUTTON_SELECT": "select",
    "BUTTON_START": "start", "BUTTON_MODE": "system", "MEDIA_RECORD": "share",
}
# When the timeline holds the state a CTS motion test names.
MOTION_MS = {
    ("AXIS_HAT_Y", -1): 4300, ("AXIS_HAT_X", 1): 4700, ("AXIS_HAT_Y", 1): 5100,
    ("AXIS_HAT_X", -1): 5500,
    ("AXIS_Y", -1): 1200, ("AXIS_X", 1): 1576, ("AXIS_Y", 1): 1952, ("AXIS_X", -1): 2328,
    ("AXIS_RZ", -1): 2700, ("AXIS_Z", 1): 3076, ("AXIS_RZ", 1): 3452, ("AXIS_Z", -1): 3828,
    ("AXIS_LTRIGGER", 1): 6300, ("AXIS_RTRIGGER", 1): 7300,
}
# (device, feature request, report id, bytes compared, counter byte and mask, stick bytes,
#  Sony hat byte, stem of the CTS file names)
CTS_CASES = [
    ("ds4-bt", (5,), 0x11, 12, (9, 0xFC), range(3, 7), 7, "sony_dualshock4_bluetooth"),
    ("ds4-usb", None, 0x01, 10, (7, 0xFC), range(1, 5), 5, "sony_dualshock4_usb"),
    ("dualsense-bt", None, 0x01, 10, (7, 0xFC), range(1, 5), 5,
     "sony_dualsense_bluetooth*_hid_generic"),
    ("dualsense-bt", (5,), 0x31, 12, (8, 0xFF), range(2, 6), 9, "sony_dualsense_bluetooth"),
    ("dualsense-usb", None, 0x01, 11, (7, 0xFF), range(1, 5), 8, "sony_dualsense_usb"),
    ("xbox-bt", None, 0x01, 17, None, range(1, 9), None, "microsoft_xbox2020"),
    ("xboxone-bt", None, 0x01, 17, None, range(1, 9), None, "microsoft_xboxones"),
]


def raw(report):
    """A report of a CTS test file, which writes them in two forms."""
    return bytes(report["report"] if isinstance(report, dict) else report)


def cts_file(stem, kind):
    name = stem.replace("*", f"_{kind}") if "*" in stem else f"{stem}_{kind}"
    return gen.load(CTS / f"{name}.json")


def test_cts():
    compared = 0
    for device, get, number, region, counter, sticks, hat, stem in CTS_CASES:
        data = dump(f"{device}:full:sys,click", get=get)
        ours = dict(data.reports())
        presses = {f.split()[0]: ms for ms, f in data.lines("press") if "skipped" not in f}
        presses["south"] = 1000

        def masked(report, rest=False):
            out = bytearray(report[:region])
            if counter:
                out[counter[0]] &= ~counter[1] & 0xFF
            # A Sony hat at rest is any value above 7: the synthetic CTS
            # reports use 15 where a pad (and the captured CTS reports) send 8.
            if hat is not None and out[hat] & 0x0F > 8:
                out[hat] = out[hat] & 0xF0 | 8
            for at in (sticks if rest else ()):
                out[at] = 0
            return bytes(out)

        def delta(a, b):
            return bytes(x ^ y for x, y in zip(masked(a), masked(b)))

        our_rest = ours[0]
        check(our_rest[0] == number, f"{device}: report id")
        key_deltas = {}
        for test in cts_file(stem, "keyeventtests"):
            label = test["events"][0]["keycode"]
            name = KEY_NAMES[label]
            reports = [raw(r) for r in test["reports"]]
            if reports[0][0] != number:
                # The Xbox One S "old behavior": the button alone in report 2.
                check(device == "xboxone-bt" and name == "system", f"{device}: {test['name']}")
                both = [r for _, r in data.reports() if r[0] == reports[0][0]]
                check(both == reports, f"{device}: system reports {both} against CTS {reports}")
                compared += 1
                continue
            if device == "xboxone-bt" and name == "system":
                continue  # newer firmware; padsim plays the report-2 form
            check(len(reports[0]) == len(our_rest), f"{device}: CTS report length")
            # A pad at rest: same bytes outside the sticks, whose centres
            # differ between real pads by a few counts.
            check(masked(reports[1], True) == masked(our_rest, True),
                  f"{device}: rest differs from CTS: {reports[1][:region].hex()} "
                  f"{our_rest[:region].hex()}")
            # A button: the same bits change.
            key_deltas[name] = delta(reports[0], reports[1])
            if name in ("l2", "r2"):
                # The timeline never presses the digital trigger alone:
                # it follows the analog value. Checked with the trigger below.
                continue
            check(delta(ours[presses[name]], our_rest) == key_deltas[name],
                  f"{device} {name}: {ours[presses[name]][:region].hex()} "
                  f"against CTS {reports[0][:region].hex()}")
            compared += 1
        check(len(key_deltas) >= 10, f"{device}: {len(key_deltas)} CTS keys")

        for test in cts_file(stem, "motioneventtests"):
            reports = [raw(r) for r in test["reports"]]
            extreme = [(i, axis, value) for i, event in enumerate(test["events"])
                       for axis, value in event.get("axes", {}).items()
                       if abs(value) == 1 and (axis, int(value)) in MOTION_MS]
            if not extreme:
                continue
            index, axis, value = extreme[0]
            mine = ours[MOTION_MS[axis, int(value)]]
            theirs = masked(reports[index])
            changed = delta(reports[index], reports[-1])
            if axis.endswith("TRIGGER") and "l2" in key_deltas:
                # A real Sony pad sets the digital bit with the analog value;
                # the CTS file moves one at a time.
                digital = key_deltas["l2" if axis == "AXIS_LTRIGGER" else "r2"]
                theirs = bytes(x | y for x, y in zip(theirs, digital))
                changed = bytes(x | y for x, y in zip(changed, digital))
            # The bytes the timeline moves hold the CTS values. A stick at
            # rest reads 0x7f in some CTS files and 0x80 here, so values
            # are compared and not differences.
            moved = [i for i, x in enumerate(delta(mine, our_rest)) if x]
            message = (f"{device} {test['name']}: {mine[:region].hex()} "
                       f"against CTS {reports[index][:region].hex()}")
            check(moved and all(masked(mine)[i] == theirs[i] for i in moved), message)
            # The captured Xbox reports also carry the drift of the stick
            # that is not under test; the synthetic Sony ones change nothing else.
            if not device.startswith("xbox"):
                check(moved == [i for i, x in enumerate(changed) if x], message)
            compared += 1
    return f"{compared} CTS reports matched"


# ----------------------------------------------------------------- clones

def parse_setup(data):
    check(len(data) == 1116, f"uinput setup is {len(data)} bytes")
    name = data[:80].split(b"\0")[0].decode()
    bus, vendor, product, version, effects = struct.unpack_from("<HHHHI", data, 80)
    table = struct.unpack_from("<256i", data, 92)
    ranges = {code: (table[64 + code], table[code], table[128 + code], table[192 + code])
              for code in range(64) if table[code] or table[64 + code]}
    return dict(name=name, bus=bus, vendor=vendor, product=product, version=version,
                effects=effects, ranges=ranges)


def clone_events(data, channel):
    """Events written to one node as (ms, type, code, value), setup first."""
    writes = [(ms, d) for ms, _, c, d in data.writes if c == channel]
    out = []
    for ms, chunk in writes[1:]:
        if len(chunk) == 1116:  # connected again: the same setup
            check(chunk == writes[0][1], "second setup differs")
            continue
        check(len(chunk) % 24 == 0 and chunk[-8:] == bytes(8), "event write is not whole")
        for at in range(0, len(chunk), 24):
            check(chunk[at:at + 16] == bytes(16), "event time is set")
            out.append((ms, *struct.unpack_from("<HHi", chunk, at + 16)))
        check(out[-1][1:] == (EV_SYN, 0, 0), "write does not end with a sync")
    return writes[0][1], out


def key_times(events):
    """code -> [(down ms, up ms)]"""
    out, open_at = {}, {}
    for ms, kind, code, value in events:
        if kind != EV_KEY:
            continue
        if value:
            open_at[code] = ms
        else:
            out.setdefault(code, []).append((open_at.pop(code), ms))
    check(not open_at, f"keys left down: {open_at}")
    return out


def axis_values(events, code, kind=EV_ABS):
    return [(ms, value) for ms, k, c, value in events if k == kind and c == code]


def test_clones():
    for device in CLONES:
        for options in ("", ":sys,click"):
            data = dump(f"{device}:full{options}")
            check(not data.events(), f"{device}: uhid writes")
            ioctls = [(c, n, v) for _, _, c, n, v in data.ioctls]
            check(("uinput0", "UI_SET_EVBIT", str(EV_FF)) not in ioctls and
                  not [i for i in ioctls if "FF" in i[1]], f"{device}: force feedback declared")
            channels = sorted({c for c, _, _ in ioctls})
            for channel in channels:
                mine = [(n, v) for c, n, v in ioctls if c == channel]
                # Setup, create, destroy: twice, for the replug at 19000.
                check([n for n, _ in mine].count("UI_DEV_CREATE") == 2 and
                      [n for n, _ in mine].count("UI_DEV_DESTROY") == 2 and
                      mine[-1][0] == "UI_DEV_DESTROY", f"{device} {channel}: lifecycle")
                check(("UI_SET_PHYS", "pacific-padsim/0") in mine, f"{device} {channel}: phys")

    # Xbox Series pad over USB, as xpad presents it.
    data = dump("xbox-usb:full:sys,click")
    setup, events = clone_events(data, "uinput0")
    made = parse_setup(setup)
    check((made["name"], made["bus"], made["vendor"], made["product"], made["effects"]) ==
          ("Microsoft Xbox Series S|X Controller (sim)", 3, 0x045E, 0x0B12, 0), f"{made}")
    check(made["ranges"] == {0: (-32768, 32767, 16, 128), 1: (-32768, 32767, 16, 128),
                             3: (-32768, 32767, 16, 128), 4: (-32768, 32767, 16, 128),
                             2: (0, 1023, 0, 0), 5: (0, 1023, 0, 0),
                             16: (-1, 1, 0, 0), 17: (-1, 1, 0, 0)}, f"{made['ranges']}")
    keys = key_times(events)
    names = {"south": 0x130, "east": 0x131, "west": 0x133, "north": 0x134, "l1": 0x136,
             "r1": 0x137, "select": 0x13A, "start": 0x13B, "system": 0x13C, "l3": 0x13D,
             "r3": 0x13E, "share": 167}
    presses = [(ms, f) for ms, f in data.lines("press")]
    check([f for _, f in presses] == ["east", "west", "north", "l1", "r1", "l3", "r3", "select",
                                      "start", "share", "system"], f"xbox-usb presses {presses}")
    for ms, name in presses:
        check(keys.pop(names[name]) == [(ms, ms + 152)], f"xbox-usb {name}")
    check(keys == {0x130: [(1000, 1100), (19200, 19300)]}, f"xbox-usb other keys {keys}")
    check([v for _, v in axis_values(events, 17)][:4] == [-1, 0, 1, 0] and
          [v for _, v in axis_values(events, 16)][:4] == [1, 0, -1, 0], "xbox-usb hat")
    for code in (0, 1, 3, 4):
        values = [v for _, v in axis_values(events, code)]
        check(min(values) == -32768 and max(values) == 32767, f"xbox-usb axis {code}")
    check(max(v for _, v in axis_values(events, 2)) == 1023 and
          axis_values(events, 2)[0][0] < axis_values(events, 5)[0][0], "xbox-usb triggers")
    check([f for _, f in data.lines("touch")] == ["unsent"] * 2 and
          [f for _, f in data.lines("motion")] == ["unsent"] * 3, "xbox-usb unsent lines")

    # Steam Controller, as hid-steam presents it: two nodes.
    data = dump("steam-usb:full:sys,click")
    setup, events = clone_events(data, "uinput0")
    made = parse_setup(setup)
    check((made["name"], made["bus"], made["vendor"], made["product"], made["effects"]) ==
          ("Steam Controller (sim)", 3, 0x28DE, 0x1302, 0), f"{made}")
    stick, pad = (-32767, 32767, 0, 0), (-32767, 32767, 256, 0)
    check(made["ranges"] == {0: stick, 1: stick, 3: stick, 4: stick, 16: pad, 17: pad, 18: pad,
                             19: pad, 20: (0, 32767, 0, 0), 21: (0, 32767, 0, 0)}, "steam ranges")
    labels = {"south": "BUTTON_A", "east": "BUTTON_B", "west": "BUTTON_X", "north": "BUTTON_Y",
              "l1": "BUTTON_L1", "r1": "BUTTON_R1", "select": "BUTTON_SELECT",
              "start": "BUTTON_START", "system": "BUTTON_MODE", "l3": "BUTTON_THUMBL",
              "r3": "BUTTON_THUMBR", "grip-l": "BUTTON_C", "grip-r": "BUTTON_Z",
              "grip-l2": "BUTTON_1", "grip-r2": "BUTTON_2", "quick": "BUTTON_3",
              "pad": "BUTTON_4"}
    code_of = {label: code for code, label in STEAM_KEYS.items()}
    keys = key_times(events)
    presses = data.lines("press")
    check([f for _, f in presses] == ["east", "west", "north", "l1", "r1", "l3", "r3", "select",
                                      "start", "grip-l", "grip-r", "grip-l2", "grip-r2", "quick",
                                      "system", "pad"], f"steam presses {presses}")
    for ms, name in presses:
        check(keys.pop(code_of[labels[name]]) == [(ms, ms + 152)], f"steam {name}")
    # The click option presses both pads; the triggers close their switch
    # near the end of the travel; the d-pad is four keys, clockwise from up.
    check(keys.pop(code_of["BUTTON_5"]) == keys_at(presses, "pad"), "steam right pad press")
    check(keys.pop(code_of["BUTTON_A"]) == [(1000, 1100), (19200, 19300)], "steam gesture")
    left, right = keys.pop(code_of["BUTTON_L2"]), keys.pop(code_of["BUTTON_R2"])
    check(len(left) == len(right) == 1 and 6200 < left[0][0] < 6300 < left[0][1] < 6400 and
          right[0][0] == left[0][0] + 1000, f"steam trigger switches {left} {right}")
    dpad = sorted((ms, code) for code in (544, 545, 546, 547) for ms, _ in keys.pop(code))
    check([code for _, code in dpad] == [544, 547, 545, 546, 544] and dpad[0][0] == 4200 and
          not keys, f"steam d-pad {dpad} and other keys {keys}")
    for code in (0, 1, 3, 4):
        values = [v for _, v in axis_values(events, code)]
        check(min(values) == -32767 and max(values) == 32767, f"steam axis {code}")
    check(axis_values(events, 21)[0][0] == 5804 and axis_values(events, 20)[0][0] == 6804 and
          max(v for _, v in axis_values(events, 21)) == 32767, "steam triggers")
    # Left pad: one finger right then up (up is positive), then both pads.
    xs, ys = dict(axis_values(events, 16)), dict(axis_values(events, 17))
    check(near(xs[11000], -26214, 4) and near(max(xs.values()), 26214, 4) and
          near(max(ys.values()), 26214, 300) and xs[11960] == 0 and ys[11960] == 0,
          f"steam left pad {xs[11000]} {max(xs.values())} {max(ys.values())}")
    right_x = dict(axis_values(events, 18))
    check(min(ms for ms in right_x) >= 12000 and near(max(right_x.values()), 16383, 40) and
          near(min(v for ms, v in xs.items() if ms >= 12000), -16384, 40) and
          right_x[12960] == 0, "steam right pad")
    # 252 ms into each touch phase: 52 % of the way right; 13 % out from the centre.
    check([f for _, f in data.lines("touch")] == ["1 x=1309 y=0", "1 x=-8585 y=0", "2 x=8583 y=0"],
          f"steam touch log {data.lines('touch')}")

    setup, events = clone_events(data, "uinput1")
    made = parse_setup(setup)
    check(made["name"] == "Steam Controller Motion Sensors (sim)" and made["product"] == 0x1302,
          f"{made}")
    check(made["ranges"] == {**{c: (-32768, 32768, 128, 0) for c in (0, 1, 2)},
                             **{c: (-32768, 32768, 0, 0) for c in (3, 4, 5)}}, "sensor ranges")
    extra = {(n, v) for _, _, c, n, v in data.ioctls if c == "uinput1"}
    check({("UI_SET_PROPBIT", "6"), ("UI_SET_EVBIT", "4"), ("UI_SET_MSCBIT", "5")} <= extra and
          ("UI_SET_EVBIT", "1") not in extra, "sensor node declarations")
    check(axis_values(events, 1)[0] == (0, 16384), "gravity at rest")
    clock = axis_values(events, 5, EV_MSC)
    check(len(clock) == 4625 and clock[1] == (4, 4000) and clock[250] == (1000, 1000000),
          "sensor clock")
    # Only changes are written, so the value at a time is the last one before it.
    for code, at in ((4, 13252), (3, 14252), (5, 15252)):
        values = axis_values(events, code)
        peak = [v for ms, v in values if ms <= at][-1]
        trough = [v for ms, v in values if ms <= at + 500][-1]
        check(near(peak, 1440, 1) and near(trough, -1440, 1) and
              all(at - 252 <= ms <= at + 748 for ms, _ in values),
              f"steam gyro {code}: {peak} {trough}")
    check(not keys_of(events), "keys on the sensor node")


def keys_at(presses, name):
    return [(ms, ms + 152) for ms, f in presses if f == name]


def keys_of(events):
    return [e for e in events if e[1] == EV_KEY]


# ---------------------------------------------------- the other timelines

def test_timelines():
    # axes: the session-safe one. No button, no hat, no left stick.
    for device in UHID_DEVICES:
        data = dump(f"{device}:axes:sys,click")
        walked = hidwalk.walk(gen.register(CTS, device)["descriptor"])
        names = USAGES[device]
        sony = names is SONY_USAGES
        seen_stick = seen_left = seen_right = False
        for ms, report in data.reports():
            check(report[0] == 1 and ms < 5000, f"{device}: axes report at {ms}")
            values = hidwalk.decode(walked, report)
            width = next(f.size for f in walked if f.usage == names["lx"] and f.report == 1)
            centre = 1 << (width - 1)
            # Not even the digital bits of the triggers: they are keys.
            down = {b for b in BUTTONS if b in names and values.get(names[b])}
            check(not down, f"{device} axes: buttons {down}")
            check(values[names["lx"]] == values[names["ly"]] == centre and
                  values[names["hat"]] == (8 if sony else 0), f"{device} axes: left stick or hat")
            seen_stick |= values[names["rx"]] != centre
            seen_left |= values[names["lt"]] > 0
            seen_right |= values[names["rt"]] > 0
        check(seen_stick and seen_left and seen_right, f"{device}: axes moved nothing")
        check([n for _, n in data.lines("mark")] ==
              ["idle", "stick-right", "trigger-left", "trigger-right", "idle"] and
              [ms for ms, _ in data.lines("disconnect")] == [5000] and not data.lines("press"),
              f"{device}: axes log")
    for device in CLONES:
        data = dump(f"{device}:axes:sys,click")
        _, events = clone_events(data, "uinput0")
        check(not keys_of(events), f"{device} axes: keys {keys_of(events)}")
        moved = {e[2] for e in events if e[1] == EV_ABS}
        check(moved == ({3, 4, 20, 21} if device == "steam-usb" else {3, 4, 2, 5}),
              f"{device} axes: moved {moved}")

    # hold: connect, one press, rest. replug: two seconds on, two off.
    data = dump("xbox-bt:hold", ms=9000)
    check([ms for ms, _ in data.lines("connect")] == [0] and
          [ms for ms, _ in data.lines("disconnect")] == [9000] and len(data.reports()) == 2250,
          "hold")
    data = dump("xbox-bt:replug", ms=9000)
    check([ms for ms, _ in data.lines("connect")] == [0, 4000, 8000] and
          [ms for ms, _ in data.lines("disconnect")] == [2000, 6000, 9000], "replug")
    kinds = [kind for _, kind, _ in data.events() if kind != INPUT2]
    check(kinds == [CREATE2, DESTROY] * 3, f"replug events {kinds}")
    # loop: after the first pass it starts again at the sticks.
    data = dump("xbox-bt:loop", ms=40000)
    check([ms for ms, _ in data.lines("connect")] == [0, 19000, 37800] and
          [ms for ms, f in data.lines("mark") if f == "stick-left"] == [1200, 20000, 38800],
          f"loop {data.lines('connect')}")
    first = [r for ms, r in data.reports() if 1200 <= ms < 17000]
    second = [r for ms, r in data.reports() if 20000 <= ms < 35800]
    check(first == second, "loop passes differ")
    # hz: fewer reports, same script.
    slow = dump("xbox-bt:full:hz=50")
    check(len(slow.reports()) == 925 and slow.lines("mark") == dump("xbox-bt:full").lines("mark"),
          "hz=50")
    # Four pads at once keep their own slots and clocks.
    four = dump("ds4-bt:full dualsense-usb:axes steam-usb:hold xbox-bt:replug:hz=100", ms=6000)
    check(len(four.reports(0)) == 1500 and len(four.reports(1)) == 1250 and
          len(four.reports(3)) == 400 and {s for _, s, _, _ in four.writes} == {0, 1, 2, 3},
          "four pads")


def test_determinism():
    cases = [(f"{d}:full:sys,click", wake_of(d)) for d in UHID_DEVICES + CLONES]
    cases.append(("ds4-bt:loop dualsense-usb:axes steam-usb:replug xbox-usb:full:hz=60", (5,)))
    emulator = shutil.which("qemu-aarch64")
    size = 0
    for mode, get in cases:
        first = dump(mode, get).text
        _dumps.clear()
        check(dump(mode, get).text == first, f"two dumps of {mode} differ")
        size += len(first)
        if emulator and ARM64.exists():
            check(dump(mode, get, binary=ARM64).text == first, f"arm64 dump of {mode} differs")
            _dumps.clear()
    if not (emulator and ARM64.exists()):
        notes.append("arm64 dump not compared (no qemu-aarch64 or no arm64 build)")
        return f"{len(cases)} modes, {size} bytes, twice on the host"
    return f"{len(cases)} modes, {size} bytes, twice on the host and once as arm64 under qemu-aarch64"


# ------------------------------------------------------------------- live

class Live:
    """padsim running against socket pairs that stand in for the kernel."""

    def __init__(self, uhid=4, uinput=3, removal_ms=0):
        self.directory = pathlib.Path(tempfile.mkdtemp(prefix="padsim-test-"))
        self.root = os.geteuid() == 0
        if self.root:
            os.chown(self.directory, 2000, 2000)
        os.chmod(self.directory, 0o755)
        pairs = [socket.socketpair(socket.AF_UNIX, socket.SOCK_SEQPACKET)
                 for _ in range(uhid + uinput)]
        self.uhid = [a for a, _ in pairs[:uhid]]
        self.uinput = [a for a, _ in pairs[uhid:]]
        theirs = [b for _, b in pairs]
        for mine in self.uhid + self.uinput:
            mine.settimeout(3)
        self.pool = [b.fileno() for b in theirs]
        command = [str(HOST), "--dir", str(self.directory), "--test-descriptors"]
        if removal_ms:
            # A socket pair removes nothing, so it takes no time either.
            # This is how long the stand-in kernel takes to remove a device.
            command += ["--test-removal-ms", str(removal_ms)]
        if uhid:
            command += ["--uhid", ",".join(str(fd) for fd in self.pool[:uhid])]
        if uinput:
            command += ["--uinput", ",".join(str(fd) for fd in self.pool[uhid:])]
        self.process = subprocess.Popen(command, pass_fds=self.pool, stderr=subprocess.PIPE)
        for b in theirs:
            b.close()
        self.start_line = self.process.stderr.readline().decode()

    def mode(self, text):
        """The operator's way: write beside, then rename over."""
        new = self.directory / "pad-mode.new"
        new.write_text(text)
        os.chmod(new, 0o644)
        os.replace(new, self.directory / "pad-mode")

    def log(self):
        path = self.directory / "pad-log"
        return path.read_text().splitlines() if path.is_file() else []

    def cpu(self):
        """Processor seconds padsim has used."""
        fields = pathlib.Path(f"/proc/{self.process.pid}/stat").read_text().rsplit(")", 1)[1].split()
        return (int(fields[11]) + int(fields[12])) / os.sysconf("SC_CLK_TCK")

    def arrivals(self, sock, seconds):
        """(arrival time, event type) of everything a stand-in gets in that time."""
        out, end = [], time.monotonic() + seconds
        sock.settimeout(0.02 if seconds else 0)
        try:
            while True:
                try:
                    data = sock.recv(8192)
                except (socket.timeout, BlockingIOError):
                    if time.monotonic() >= end:
                        return out
                    continue
                out.append((time.monotonic(), struct.unpack_from("<I", data)[0]))
                if seconds and out[-1][0] >= end:
                    return out
        finally:
            sock.settimeout(3)

    def wait_log(self, pattern, timeout=3.0, drain=()):
        """Lines of the log that match, once there is one. A stand-in in
        `drain` is emptied meanwhile: padsim writes without waiting, and a
        full socket would count as a failed write."""
        end = time.monotonic() + timeout
        while time.monotonic() < end:
            found = [line for line in self.log() if re.search(pattern, line)]
            if found:
                return found
            for sock in drain:
                self.arrivals(sock, 0)
            time.sleep(0.01)
        raise AssertionError(f"no log line matches {pattern!r}: {self.log()[-8:]}")

    def read(self, sock, want, timeout=3.0):
        """Next event of one type from a uhid stand-in, skipping reports."""
        end = time.monotonic() + timeout
        while time.monotonic() < end:
            data = sock.recv(8192)
            kind = struct.unpack_from("<I", data)[0]
            if kind == want:
                return data[4:]
            check(kind in (INPUT2, CREATE2, DESTROY, GET_REPORT_REPLY, SET_REPORT_REPLY),
                  f"legacy or unknown event type {kind}")
        raise AssertionError(f"no event of type {want}")

    def setup(self, index):
        """Next device setup on a uinput stand-in, skipping earlier events."""
        while True:
            data = self.uinput[index].recv(4096)
            if len(data) == 1116:
                return data

    def close(self):
        self.process.kill()
        self.process.wait()
        self.process.stderr.close()
        for sock in self.uhid + self.uinput:
            sock.close()
        shutil.rmtree(self.directory)


def test_live():
    live = Live()
    try:
        # No mode file yet: off, and one line that says why.
        check(live.wait_log(r"bad-mode") == ["0 - - bad-mode reason=missing"], "missing mode")
        # The start line is where the loader reads the identity: Linux 4.4
        # has no NoNewPrivs line in the status file.
        want = (r"padsim: uid=(\d+) gid=(\d+) groups=(\d+) no_new_privs=1 uhid=4 uinput=3 dir=%s\n"
                % re.escape(str(live.directory)))
        started = re.fullmatch(want, live.start_line)
        check(started, f"start line: {live.start_line!r}")
        check(started.groups() == (("2000", "2000", "0") if live.root else
                                   (str(os.getuid()), str(os.getgid()), started.group(3))),
              f"start line identity: {live.start_line!r}")
        status = pathlib.Path(f"/proc/{live.process.pid}/status").read_text()
        field = dict(line.split(":\t", 1) for line in status.splitlines() if ":\t" in line)
        check(field.get("NoNewPrivs", "1") == "1", "no_new_privs is not set")
        if live.root:
            check(field["Uid"].split() == ["2000"] * 4 and field["Gid"].split() == ["2000"] * 4 and
                  field["Groups"].split() == [], f"identity: {field['Uid']} {field['Groups']}")
            check(field["CapEff"].strip("0") == "" and field["CapPrm"].strip("0") == "",
                  "capabilities left")
        else:
            notes.append("live test ran unprivileged: the drop to UID 2000 was not exercised")

        start = time.monotonic()
        live.mode("ds4-bt:hold xbox-usb:hold\n")
        made = parse_create(live.read(live.uhid[0], CREATE2))
        check(made["name"] == "Wireless Controller (sim)" and made["uniq"] == "02:50:53:49:4d:00",
              f"live create {made['name']}")
        check(time.monotonic() - start < 1.0, "mode file was not noticed within a second")
        setup = live.uinput[0].recv(4096)
        check(parse_setup(setup)["name"] == "Microsoft Xbox Series S|X Controller (sim)", "clone")
        first = live.uinput[0].recv(4096)
        check(len(first) % 24 == 0, "clone events")

        # What hid-sony does at probe: ask for the calibration and check it.
        uhid = live.uhid[0]
        report = live.read(uhid, INPUT2)
        check(report[2] == 0x01 and len(report) == 12, "short report before the request")
        uhid.send(struct.pack("<IIBB", GET_REPORT, 77, 0x05, 0))
        reply = live.read(uhid, GET_REPORT_REPLY)
        serial, error, size = struct.unpack_from("<IHH", reply)
        body = reply[8:]
        check((serial, error, size) == (77, 0, 41) and body[0] == 0x05 and
              body[-4:] == struct.pack("<I", zlib.crc32(b"\xa3" + body[:-4])), "calibration reply")
        deadline = time.monotonic() + 2
        while True:
            report = live.read(uhid, INPUT2)[2:]
            if report[0] == 0x11:
                break
            check(time.monotonic() < deadline, "no long report after the calibration request")
        check(len(report) == 78 and
              report[-4:] == struct.pack("<I", zlib.crc32(b"\xa1" + report[:-4])), "live checksum")
        # Unknown id: an error, at once.
        asked = time.monotonic()
        uhid.send(struct.pack("<IIBB", GET_REPORT, 78, 0x77, 0))
        reply = live.read(uhid, GET_REPORT_REPLY)
        check(struct.unpack_from("<IHH", reply) == (78, 5, 0) and time.monotonic() - asked < 0.5,
              "unknown id reply")

        # Rumble and light bar, both ways the kernel can send them.
        out = bytearray(78)
        out[0], out[1], out[3], out[6], out[7], out[8] = 0x11, 0xC0, 0x07, 0x40, 0x80, 0xFF
        out[-4:] = struct.pack("<I", zlib.crc32(b"\xa2" + bytes(out[:-4])))
        uhid.send(struct.pack("<I", OUTPUT) + bytes(out).ljust(4096, b"\0") +
                  struct.pack("<HB", 78, 1))
        line = live.wait_log(r" output .*via=output")[0]
        check("id=0x11 size=78" in line and "known=1 crc=ok" in line and "weak=40" in line and
              "strong=80" in line and "red=ff" in line and bytes(out).hex() in line, line)
        out[6] = 0x41
        uhid.send(struct.pack("<IIBBH", SET_REPORT, 79, 0x11, 1, 78) + bytes(out))
        reply = live.read(uhid, SET_REPORT_REPLY)
        check(struct.unpack_from("<IH", reply) == (79, 0), "set-report reply")
        check("crc=bad" in live.wait_log(r"via=set-report")[0], "bad checksum not reported")
        uhid.send(struct.pack("<IIBBH", SET_REPORT, 80, 0x66, 0, 2) + b"\x66\x01")
        check(struct.unpack_from("<IH", live.read(uhid, SET_REPORT_REPLY)) == (80, 5),
              "unknown set-report")
        live.wait_log(r"set-report id=0x66 type=feature size=2 known=0 hex=6601")
        # A request without a single byte still gives a whole line.
        uhid.send(struct.pack("<IIBBH", SET_REPORT, 82, 0x67, 0, 0))
        check(struct.unpack_from("<IH", live.read(uhid, SET_REPORT_REPLY)) == (82, 5),
              "empty set-report")
        live.wait_log(r"set-report id=0x67 type=feature size=0 known=0 hex=$")
        uhid.send(struct.pack("<I", OUTPUT) + bytes(4096) + struct.pack("<HB", 0, 1))
        live.wait_log(r"output id=0x00 size=0 via=output known=0 hex=$")
        for kind, word in ((START, "start"), (OPEN, "open"), (CLOSE, "close"), (STOP, "stop")):
            uhid.send(struct.pack("<IQ", kind, 7 if kind == START else 0))
            live.wait_log(rf"^\d+ 0 ds4-bt {word}")

        # Pace: 250 reports a second, counted from an empty socket.
        live.arrivals(uhid, 0)
        live.read(uhid, INPUT2)
        began, count = time.monotonic(), 0
        while time.monotonic() - began < 0.5:
            live.read(uhid, INPUT2)
            count += 1
        check(100 <= count <= 135, f"{count} reports in half a second")

        # Only what it was given, plus its log and the pipe by which its
        # helper threads wake the loop.
        try:
            held = f"/proc/{live.process.pid}/fd"
            names = sorted(int(n) for n in os.listdir(held))
            extra = sorted(re.sub(r"\[\d+\]", "", os.readlink(f"{held}/{fd}"))
                           for fd in names if fd > 2 and fd not in live.pool)
            check(extra == [str(live.directory / "pad-log"), "pipe:", "pipe:"],
                  f"descriptors beyond the pool, the log and the wake pipe: {extra}")
        except PermissionError:
            # padsim is not dumpable, so only root may look.
            notes.append("descriptor list of the running padsim not readable without root")

        for line in live.log():
            check(re.fullmatch(r"\d+ (-|\d) \S+ [a-z-]+( .*)?", line), f"log line: {line}")
        check(live.log()[0] == "0 - - mode settle=0 line=ds4-bt:hold xbox-usb:hold" and
              live.log()[1].startswith("0 0 ds4-bt connect id=054c:05c4 bus=5"), live.log()[:2])

        # The same text under a new inode restarts the timeline: destroy,
        # at least 200 ms, create.
        live.mode("ds4-bt:hold xbox-usb:hold\n")
        live.read(uhid, DESTROY)
        gone = time.monotonic()
        made = live.read(uhid, CREATE2)
        waited = time.monotonic() - gone
        check(0.19 <= waited < 0.6, f"{waited:.3f} s between destroy and create")
        check(live.read(uhid, INPUT2)[2] == 0x01, "restart did not return to the short report")
        check(parse_setup(live.setup(0))["product"] == 0x0B12, "clone was not set up again")
        settle = int(re.search(r"settle=(\d+)", live.wait_log(r"mode settle=")[0]).group(1))
        check(settle == 200, f"settle {settle}")
        check(not [line for line in live.log() if "get-report" in line], "log was not truncated")

        # A file rewritten in place can be read while it is empty. It is
        # read again when its text arrives, also within the same tick of
        # the file system's clock (the modification time is put back).
        rewritten = os.open(live.directory / "pad-mode", os.O_WRONLY | os.O_TRUNC)
        live.wait_log(r"bad-mode reason=empty")
        before = os.fstat(rewritten)
        os.write(rewritten, b"ds4-bt:hold xbox-usb:hold\n")
        os.utime(rewritten, ns=(before.st_atime_ns, before.st_mtime_ns))
        os.close(rewritten)
        live.wait_log(r"mode settle=\d+ line=ds4-bt:hold xbox-usb:hold$")
        live.read(uhid, CREATE2)
        check(parse_setup(live.setup(0))["product"] == 0x0B12, "clone after the rewrite")

        # Malformed, too many for the pool, and off.
        live.mode("ds4-bt:warp\n")
        live.read(uhid, DESTROY)
        live.wait_log(r"bad-mode reason=timeline")
        check(live.log() == ["0 - - bad-mode reason=timeline"], live.log())
        live.mode("steam-usb xbox-usb xbox-usb\n")
        live.wait_log(r"bad-mode reason=pool")
        check(live.log() == ["0 - - bad-mode reason=pool"], live.log())
        live.mode("steam-usb:hold xbox-usb:hold\n")
        names = [parse_setup(live.setup(i))["name"] for i in range(3)]
        check(names == ["Steam Controller (sim)", "Steam Controller Motion Sensors (sim)",
                        "Microsoft Xbox Series S|X Controller (sim)"], f"{names}")
        # The log stops at 256 KiB and says so; padsim goes on.
        live.mode("ds4-bt:hold\n")
        live.read(uhid, CREATE2)
        flood = struct.pack("<I", OUTPUT) + bytes(out).ljust(4096, b"\0") + struct.pack("<HB", 78, 1)
        for _ in range(1100):
            uhid.send(flood)
        live.wait_log(r"^\d+ - - log-full$")
        size = (live.directory / "pad-log").stat().st_size
        check(250 * 1024 < size <= 256 * 1024, f"log size {size}")
        uhid.send(struct.pack("<IIBB", GET_REPORT, 81, 0x05, 0))
        check(struct.unpack_from("<IHH", live.read(uhid, GET_REPORT_REPLY)) == (81, 0, 41),
              "no answer after the log filled")
        check((live.directory / "pad-log").stat().st_size == size, "log grew past its cap")

        live.mode("off\n")
        live.wait_log(r"mode settle=\d+ line=off$")
        os.unlink(live.directory / "pad-mode")
        live.wait_log(r"bad-mode reason=missing")
        check(live.process.poll() is None, "padsim exited")
    finally:
        live.close()

    test_live_removal()
    test_live_faults()

    # A smaller pool is accepted and limits what can be played.
    live = Live(uhid=1, uinput=0)
    try:
        live.mode("xbox-bt:hold\n")
        check(parse_create(live.read(live.uhid[0], CREATE2))["product"] == 0x0B13, "one-descriptor pool")
        live.mode("xbox-bt:hold xbox-bt:hold\n")
        live.wait_log(r"bad-mode reason=pool")
        live.mode("off\n")
        live.wait_log(r"line=off")
        live.mode("xbox-usb\n")
        live.wait_log(r"bad-mode reason=pool")
    finally:
        live.close()
    # A descriptor that is not open is refused before anything else.
    done = subprocess.run([str(HOST), "--uhid", "97", "--dir", "/nonexistent"], capture_output=True)
    check(done.returncode == 2 and b"descriptor 97 is not open" in done.stderr, "closed descriptor")


def kinds_until(live, sock, last, timeout=3.0):
    """Event types a stand-in gets up to and with the first of type `last`."""
    seen, end = [], time.monotonic() + timeout
    while time.monotonic() < end:
        data = sock.recv(8192)
        check(data, f"padsim closed the descriptor before an event of type {last}")
        seen.append(struct.unpack_from("<I", data)[0])
        if seen[-1] == last:
            return seen
    raise AssertionError(f"no event of type {last}: {seen[-5:]}")


def test_live_removal():
    """The kernel needs 0.05 to 0.3 s to remove a device and the request
    blocks that long. Here the stand-in takes 600 ms, far more than any
    scheduling delay of this test, so the checks cannot pass by luck."""
    removal = 0.6
    live = Live(uhid=2, uinput=0, removal_ms=int(removal * 1000))
    try:
        first, second = live.uhid
        live.mode("ds4-bt:replug:hz=50 xbox-bt:hold\n")
        live.read(first, CREATE2)
        live.read(second, CREATE2)
        # The DualShock 4 leaves at 2000 ms. While the kernel is busy with
        # it, it says what a kernel says, and asks for one report too.
        live.wait_log(r"^20\d\d 0 ds4-bt disconnect$", timeout=4, drain=(second,))
        asked = time.monotonic()
        first.send(struct.pack("<IQ", CLOSE, 0))
        first.send(struct.pack("<IQ", STOP, 0))
        first.send(struct.pack("<IIBB", GET_REPORT, 90, 0x05, 0))
        # The other pad keeps its 4 ms pace through all of it.
        times = [at for at, kind in live.arrivals(second, removal + 0.2) if kind == INPUT2]
        gap = max([b - a for a, b in zip(times, times[1:])], default=9)
        check(len(times) > 100 and gap < removal / 3,
              f"the other pad waited {gap:.3f} s while one was removed ({len(times)} reports)")
        # The removed pad: nothing but the destroy, at the end of the
        # removal, and no answer to a request that nobody waits for.
        seen = kinds_until(live, first, DESTROY)
        check(set(seen) <= {INPUT2, DESTROY}, f"written during the removal: {set(seen)}")
        lines = [line.split(" ", 3)[3] for line in live.log() if " 0 ds4-bt " in line]
        tail = lines[lines.index("disconnect"):]
        check(tail[:4] == ["disconnect", "close", "stop", "request-dropped type=9"] and
              re.fullmatch(r"removed took=\d+", tail[4]), f"log of the removed pad: {tail}")
        took = int(tail[4].split("=")[1])
        check(removal * 1000 <= took < removal * 1000 + 300, f"removed took={took}")
        check(time.monotonic() - asked >= removal - 0.1, "the removal did not take its time")

        # A new mode while both pads are up: both leave at once, the new
        # log starts when the last is gone, and the next device comes 200 ms
        # after that. Events of the old devices are not the new pad's.
        live.mode("ds4-bt:hold xbox-bt:hold\n")
        live.read(first, CREATE2)
        live.read(second, CREATE2)
        live.wait_log(r" 1 xbox-bt mark idle", drain=(first, second))
        changed = time.monotonic()
        live.mode("dualsense-bt:hold\n")
        time.sleep(0.1)
        second.send(struct.pack("<IQ", CLOSE, 0))
        second.send(struct.pack("<IQ", STOP, 0))
        check(not [line for line in live.log() if "dualsense" in line],
              "the new log began before the old devices were gone")
        kinds_until(live, second, DESTROY)
        gone = time.monotonic()
        check(removal <= gone - changed < removal + 0.4,
              f"two pads took {gone - changed:.3f} s to leave: one after the other")
        # Late news on a descriptor between its devices is nobody's.
        first.send(struct.pack("<IQ", STOP, 0))
        seen = kinds_until(live, first, CREATE2)
        made = time.monotonic()
        check(seen.count(DESTROY) == 1 and 0.19 <= made - gone < 0.6,
              f"{made - gone:.3f} s between the last removal and the next create")
        live.wait_log(r" 0 dualsense-bt mark idle")
        log = live.log()
        check(log[0] == "0 - - mode settle=200 line=dualsense-bt:hold" and
              re.fullmatch(r"20\d 0 dualsense-bt connect .*", log[1]) and
              not [line for line in log if re.search(r" (close|stop|removed|disconnect)", line)],
              f"log after the change: {log[:4]}")

        # Asked to stop, it removes its pads first and says so.
        live.process.send_signal(signal.SIGTERM)
        kinds_until(live, first, DESTROY)
        check(live.process.wait(timeout=3) == 0, f"exit status {live.process.returncode}")
        check(re.fullmatch(r"\d+ - - exit signal=15", live.log()[-1]) and
              re.fullmatch(r"\d+ 0 dualsense-bt removed took=\d+", live.log()[-2]),
              f"log at the stop: {live.log()[-3:]}")
    finally:
        live.close()

    # A removal that is still under way when the pad is due back: the
    # create waits for it and then for the 200 ms, whatever the timeline says.
    live = Live(uhid=1, uinput=0, removal_ms=2300)
    try:
        sock = live.uhid[0]
        live.mode("xbox-bt:replug:hz=20\n")
        live.read(sock, CREATE2)
        live.read(sock, DESTROY, timeout=6)
        gone = time.monotonic()
        seen = kinds_until(live, sock, CREATE2)
        waited = time.monotonic() - gone
        check(seen == [CREATE2] and 0.19 <= waited < 0.6,
              f"{waited:.3f} s from the end of the removal to the create; before it {seen[:-1]}")
        lines = [line.split(" ", 3) for line in live.log() if " 0 xbox-bt " in line]
        events = [(int(ms), event) for ms, _, _, event in lines
                  if event.split()[0] in ("disconnect", "defer", "removed", "connect")]
        check([e.split()[0] for _, e in events] ==
              ["connect", "disconnect", "defer", "removed", "connect"] and
              2000 <= events[1][0] < 2100 and 4000 <= events[2][0] < 4100 and
              events[4][0] >= events[3][0] + 199, f"log of a slow removal: {events}")
    finally:
        live.close()


def test_live_faults():
    live = Live(uhid=2, uinput=1)
    try:
        first, second = live.uhid
        # A FIFO where the log should be: nothing may wait for a reader.
        live.wait_log(r"bad-mode reason=missing")
        os.mkfifo(live.directory / "fifo")
        if live.root:
            os.chown(live.directory / "fifo", 2000, 2000)
        os.replace(live.directory / "fifo", live.directory / "pad-log")
        live.mode("xbox-bt:hold:hz=2 xbox-bt:hold\n")
        live.read(first, CREATE2, timeout=1.5)
        # And with a reader, where the open succeeds: not written to.
        reader = os.open(live.directory / "pad-log", os.O_RDONLY | os.O_NONBLOCK)
        live.mode("xbox-bt:hold:hz=2 xbox-bt:hold\n")
        live.read(first, DESTROY)
        live.read(first, CREATE2)
        try:
            check(os.read(reader, 4096) == b"", "padsim wrote its log into a FIFO")
        except BlockingIOError:
            raise AssertionError("padsim holds a FIFO open as its log")
        os.close(reader)
        os.unlink(live.directory / "pad-log")
        live.mode("xbox-bt:hold:hz=2 xbox-bt:hold\n")
        live.read(first, DESTROY)
        live.read(first, CREATE2)

        # A stopped process owes its reports and sends them when it runs
        # again, closer together; the log says once that they were late.
        live.wait_log(r" 1 xbox-bt mark gesture", drain=(second,))
        os.kill(live.process.pid, signal.SIGSTOP)
        time.sleep(0.4)
        live.arrivals(second, 0)
        os.kill(live.process.pid, signal.SIGCONT)
        burst = [kind for _, kind in live.arrivals(second, 0.2)].count(INPUT2)
        check(burst >= 125, f"{burst} reports in the 200 ms after a 400 ms stop")
        late = live.wait_log(r" 1 xbox-bt late ms=\d+$", drain=(second,))
        check(300 <= int(late[0].rsplit("=", 1)[1]) < 1500, f"late line {late}")
        live.arrivals(second, 0.3)
        late = [line for line in live.log() if " 1 xbox-bt late " in line]
        check(len(late) == 1, f"late lines {late}")

        # The other end of a descriptor closes. /dev/uhid cannot do that; a
        # stand-in can, and the pad must stop, not spin, with its
        # neighbour still playing.
        used = live.cpu()
        first.shutdown(socket.SHUT_RDWR)
        live.wait_log(r" 0 xbox-bt error read=0$", timeout=1.0)
        times = [at for at, kind in live.arrivals(second, 0.6) if kind == INPUT2]
        check(len(times) > 100, f"the neighbour sent {len(times)} reports in 0.6 s")
        check(live.cpu() - used < 0.2, f"{live.cpu() - used:.2f} s of processor in 0.6 s")
        check(live.process.poll() is None, "padsim exited")
    finally:
        errors = b""
        live.process.kill()
        try:
            errors = live.process.communicate(timeout=3)[1]
        finally:
            live.close()
    # One complaint for each mode read while the FIFO was there: without
    # a reader the open itself fails, with one the file type is refused.
    check(errors.count(b"pad-log: ") == 2 and b"pad-log: No such device or address\n" in errors and
          b"pad-log: not a regular file\n" in errors, f"standard error: {errors!r}")


def main():
    check(HOST.exists(), "build/padsim-host is missing: run build.sh")
    results = []
    for test in (test_static, test_layout_files, test_create, test_walker, test_long_reports,
                 test_features, test_cts, test_clones, test_timelines, test_determinism,
                 test_live):
        began = time.monotonic()
        detail = test()
        results.append(f"{test.__name__[5:]} {time.monotonic() - began:.1f}s"
                       + (f" ({detail})" if detail else ""))
    for line in results:
        print("  " + line)
    for note in notes:
        print("  note: " + note)
    print("padsim tests passed.")


if __name__ == "__main__":
    main()
