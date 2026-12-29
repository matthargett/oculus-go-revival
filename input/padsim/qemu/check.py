#!/usr/bin/env python3
"""Reads the console log of one padsim boot under qemu, checks what the
kernel made of the simulated pads against the timeline, and prints a
transcript that does not change from run to run.

    check.py RAW-LOG > TRANSCRIPT        exit 1 if a check failed

The timeline is restated here from its description (64 stick steps in
1500 ms clockwise from up, a 1000 ms trigger ramp, one button per 200 ms,
two touch phases, three motion phases) and is computed with math.sin, not
with the table padsim uses, so an error in that table shows as a failed
check. The key codes are derived from the HID usages by the rule of
hid-input.c (Button n of a gamepad is 0x130 + n - 1) and from hid-sony.c;
the transcript shows what the kernel reported next to what was expected.
"""
import math
import re
import sys

# Events lag the timeline by the tick of the player and the latency of
# the kernel, and a tick the player was not scheduled for is sent late
# with the next one. Values are accepted if the timeline had them within
# this.
WINDOW_MS = 12

GAMEPAD = ['BTN_SOUTH', 'BTN_EAST', 'BTN_C', 'BTN_NORTH', 'BTN_WEST', 'BTN_Z', 'BTN_TL',
           'BTN_TR', 'BTN_TL2', 'BTN_TR2', 'BTN_SELECT', 'BTN_START', 'BTN_MODE',
           'BTN_THUMBL', 'BTN_THUMBR']


def usages(**numbers):
    return {name: GAMEPAD[n - 1] for name, n in numbers.items()}


SONY = dict(
    driver='sony', nodes=['', ' Touchpad', ' Motion Sensors'],
    keys=dict(south='BTN_SOUTH', east='BTN_EAST', west='BTN_WEST', north='BTN_NORTH',
              l1='BTN_TL', r1='BTN_TR', l2='BTN_TL2', r2='BTN_TR2', select='BTN_SELECT',
              start='BTN_START', l3='BTN_THUMBL', r3='BTN_THUMBR', system='BTN_MODE'),
    axes=dict(lx='ABS_X', ly='ABS_Y', rx='ABS_RX', ry='ABS_RY', lt='ABS_Z', rt='ABS_RZ'),
    stick=(0, 128, 255), trigger=255, hat=True, touch=(1920, 942), motion=(1024 * 90, 8192))
DUALSENSE = dict(
    driver='hid-generic', nodes=[''],
    keys=usages(west=1, south=2, east=3, north=4, l1=5, r1=6, l2=7, r2=8, select=9,
                start=10, l3=11, r3=12, system=13, pad=14, mute=15),
    axes=dict(lx='ABS_X', ly='ABS_Y', rx='ABS_Z', ry='ABS_RZ', lt='ABS_RX', rt='ABS_RY'),
    stick=(0, 128, 255), trigger=255, hat=True)
XBOX_BT = dict(
    driver='hid-generic', nodes=[''],
    keys=dict(usages(south=1, east=2, west=4, north=5, l1=7, r1=8, select=11, start=12,
                     system=13, l3=14, r3=15), share='KEY_RECORD'),
    axes=dict(lx='ABS_X', ly='ABS_Y', rx='ABS_Z', ry='ABS_RZ', lt='ABS_BRAKE', rt='ABS_GAS'),
    stick=(0, 32768, 65535), trigger=1023, hat=True)
XBOXONE_BT = dict(XBOX_BT, keys=dict(XBOX_BT['keys'], select='KEY_BACK', system='KEY_HOMEPAGE'))
XBOX_USB = dict(
    driver='none', nodes=[''],
    keys=dict(south='BTN_SOUTH', east='BTN_EAST', west='BTN_NORTH', north='BTN_WEST',
              l1='BTN_TL', r1='BTN_TR', select='BTN_SELECT', start='BTN_START',
              system='BTN_MODE', l3='BTN_THUMBL', r3='BTN_THUMBR', share='KEY_RECORD'),
    axes=dict(lx='ABS_X', ly='ABS_Y', rx='ABS_RX', ry='ABS_RY', lt='ABS_Z', rt='ABS_RZ'),
    stick=(-32768, 0, 32767), trigger=1023, hat=True)
STEAM = dict(
    driver='none', nodes=['', ' Motion Sensors'],
    keys={'south': 'BTN_SOUTH', 'east': 'BTN_EAST', 'west': 'BTN_NORTH', 'north': 'BTN_WEST',
          'l1': 'BTN_TL', 'r1': 'BTN_TR', 'l2': 'BTN_TL2', 'r2': 'BTN_TR2',
          'select': 'BTN_SELECT', 'start': 'BTN_START', 'system': 'BTN_MODE',
          'l3': 'BTN_THUMBL', 'r3': 'BTN_THUMBR', 'grip-l': 'BTN_GRIPL', 'grip-r': 'BTN_GRIPR',
          'grip-l2': 'BTN_GRIPL2', 'grip-r2': 'BTN_GRIPR2', 'quick': 'BTN_BASE',
          'pad': 'BTN_THUMB'},
    axes=dict(lx='ABS_X', ly='ABS_Y', rx='ABS_RX', ry='ABS_RY', lt='ABS_HAT2Y', rt='ABS_HAT2X'),
    stick=(-32767, 0, 32767), trigger=32767, hat=False,
    dpad=['BTN_DPAD_UP', 'BTN_DPAD_RIGHT', 'BTN_DPAD_DOWN', 'BTN_DPAD_LEFT'])
PROFILES = {'ds4-bt': SONY, 'ds4v2-bt': SONY, 'ds4-usb': SONY, 'dualsense-bt': DUALSENSE,
            'edge-bt': DUALSENSE, 'dualsense-usb': DUALSENSE, 'xbox-bt': XBOX_BT,
            'xboxone-bt': XBOXONE_BT, 'xbox-usb': XBOX_USB, 'steam-usb': STEAM}

# Lines of the player's log that the timeline writes; the rest answer the
# kernel and carry the kernel's timing.
TIMED = ('mode', 'connect', 'disconnect', 'mark', 'press', 'touch', 'gyro', 'accel', 'motion',
         'bad-mode')


class Node:
    def __init__(self, event, added):
        self.event, self.added, self.deleted = event, added, None
        self.info, self.abs, self.events = [], {}, []
        self.name = self.phys = self.driver = ''


class Section:
    def __init__(self):
        self.modes, self.kernel, self.steps, self.nodes, self.watch = [], [], [], [], []


def parse(path):
    sections, section, live, node, step = [], Section(), {}, None, None
    started = False
    preamble = []
    for raw in open(path, errors='replace'):
        line = re.sub(r'^\[ *[0-9.]+\] ', '', raw.rstrip('\n'))
        if line.startswith('@# '):
            match = re.match(r'@# (\S+) \+(\d+) (.*)', line)
            if not match:
                preamble.append(line[3:])
                continue
            command = match.group(3)
            if section.steps and section.steps[-1][0] == 'events':
                # What follows the printing of the events is the next section.
                sections.append(section)
                section = Section()
            started = True
            if command.startswith('mode ') and command != 'mode off':
                section.modes.append(command[5:])
            step = [command, []]
            section.steps.append(step)
        elif line.startswith('@| ') or line.startswith('@L '):
            if step is not None:
                step[1].append(line[1:])
            else:
                preamble.append(line[3:])
        elif line.startswith('@V N '):
            fields = line.split()
            if fields[3] == 'add':
                node = live[fields[4]] = Node(fields[4], float(fields[2]))
                section.nodes.append(node)
            elif fields[3] == 'del':
                live.pop(fields[4]).deleted = float(fields[2])
            else:
                section.watch.append(' '.join(fields[3:]))
        elif line.startswith('@V   '):
            # The value read at the first look depends on whether the first
            # report had arrived, and the input numbers count up.
            text = scrub(re.sub(r' value=-?\d+$', '', line[5:]))
            node.info.append(text)
            match = re.match(r'(name|phys|driver) "?(.*?)"?$', text)
            if match:
                setattr(node, match.group(1), match.group(2))
            match = re.match(r'abs (\S+) min=(-?\d+) max=(-?\d+) fuzz=(\d+) flat=(\d+)', text)
            if match:
                node.abs[match.group(1)] = tuple(int(g) for g in match.groups()[1:])
        elif line.startswith('@V E '):
            fields = line.split()
            if fields[4] != 'SYN':
                live[fields[3]].events.append((float(fields[2]), fields[4], fields[5],
                                               int(fields[6])))
        elif re.match(r'(sony|hid-generic) \S+: ', line) or line.startswith('padsim: '):
            section.kernel.append(line)
        elif started and re.search(r'Oops|BUG|WARNING|Call trace|Unable to handle|'
                                   r'(hid|sony|input).*(fail|error)', line):
            # Only once the steps run: the lab kernel warns about missing
            # Qualcomm hardware while it boots on this machine.
            section.kernel.append('UNEXPECTED ' + line)
    sections.append(section)
    return preamble, sections


def scrub(text):
    """Takes out what differs between two runs of the same thing: the HID
    instance and input numbers, which count up, and wall times."""
    text = re.sub(r'\.[0-9A-F]{4}([:/ ]|$)', r'.NNNN\1', text)
    text = re.sub(r'input/input\d+|input/input\d+', 'input/inputN', text)
    text = re.sub(r'virtual/input/input\d+', 'virtual/input/inputN', text)
    text = re.sub(r'\b(ms|took)=\d+', r'\1=N', text)
    text = re.sub(r'pipe:\[\d+\]', 'pipe:[N]', text)
    text = re.sub(r'\bhidraw\d+', 'hidrawN', text)
    # A report read from hidraw carries the counter and the clock of the
    # moment it was read.
    text = re.sub(r'(hidraw-read .* size=\d+) hex=(..).*', r'\1 id=0x\2', text)
    return text


class Checks:
    def __init__(self):
        self.lines, self.failed = [], 0

    def ok(self, condition, text, detail=''):
        self.lines.append(('  ok   ' if condition else '  FAIL ') + text
                          + ('' if condition or not detail else ' -- ' + str(detail)))
        self.failed += not condition

    def note(self, text):
        self.lines.append('  note ' + text)


def circle(ms):
    step = int(ms * 64 // 1500)
    return math.sin(step * math.pi / 32), -math.cos(step * math.pi / 32)


def ramp(ms):
    return (ms if ms < 500 else 1000 - ms) / 500


def state_at(timeline, ms):
    """Sticks, triggers in -1..1 and 0..1 at a timeline time in ms."""
    s = dict(lx=0.0, ly=0.0, rx=0.0, ry=0.0, lt=0.0, rt=0.0)
    if timeline == 'full':
        if 1200 <= ms < 2700:
            s['lx'], s['ly'] = circle(ms - 1200)
        elif 2700 <= ms < 4200:
            s['rx'], s['ry'] = circle(ms - 2700)
        elif 5800 <= ms < 6800:
            s['lt'] = ramp(ms - 5800)
        elif 6800 <= ms < 7800:
            s['rt'] = ramp(ms - 6800)
    elif timeline == 'axes':
        if 1000 <= ms < 2500:
            s['rx'], s['ry'] = circle(ms - 1000)
        elif 2500 <= ms < 3500:
            s['lt'] = ramp(ms - 2500)
        elif 3500 <= ms < 4500:
            s['rt'] = ramp(ms - 3500)
    return s


def motion_at(ms):
    """Angular rate in units of the 90 degree per second peak, and
    gravity in g, for yaw, pitch and roll at 13, 14 and 15 seconds."""
    gyro, accel = [0.0, 0.0, 0.0], [0.0, 1.0, 0.0]
    if 13000 <= ms < 16000:
        axis = (1, 0, 2)[int((ms - 13000) // 1000)]
        turn = 2 * math.pi * ((ms - 13000) % 1000) / 1000
        gyro[axis] = math.sin(turn)
        angle = math.radians(90 / (2 * math.pi)) * (1 - math.cos(turn))
        if axis == 0:
            accel[1], accel[2] = math.cos(angle), math.sin(angle)
        if axis == 2:
            accel[1], accel[0] = math.cos(angle), -math.sin(angle)
    return gyro, accel


def spread(function, ms):
    # At whole milliseconds too: the ramps turn there.
    values = [function(max(0.0, base + d)) for d in range(-WINDOW_MS, WINDOW_MS + 1)
              for base in (ms, math.floor(ms))]
    return min(values), max(values)


def follow(checks, label, events, expected, tolerance):
    """Every event of one axis against the timeline value at its time."""
    worst, bad = 0.0, None
    for ms, value in events:
        low, high = spread(expected, ms)
        error = max(low - value, value - high, 0)
        if error > worst:
            worst, bad = error, (round(ms), value, round(low), round(high))
    checks.ok(worst <= tolerance and events, '%s follows the timeline: %d or more events, '
              'error within %d' % (label, len(events) // 10 * 10, tolerance), bad)


def keys_of(node, offset, first=None, last=None):
    out = []
    for at, kind, code, value in node.events:
        ms = (at - node.added) * 1000 + offset
        if kind == 'KEY' and (first is None or first <= ms < last):
            out.append((ms, code, value))
    return out


def axis_of(node, code, offset):
    return [((at - node.added) * 1000 + offset, value) for at, kind, name, value in node.events
            if kind == 'ABS' and name == code]


def presses(checks, label, keys, expected):
    """Expected is a list of (code, down ms, up ms)."""
    downs = [(code, ms) for ms, code, value in keys if value == 1]
    ups = {}
    for ms, code, value in keys:
        if value == 0:
            ups.setdefault(code, []).append(ms)
    got = ' '.join(code for code, ms in downs)
    want = ' '.join(code for code, down, up in expected)
    checks.ok(got == want, '%s: %s' % (label, want or 'none'), 'kernel reported ' + got)
    late = [(code, round(ms)) for (code, ms), (_, down, up) in zip(downs, expected)
            if not -WINDOW_MS <= ms - down <= WINDOW_MS
            or not any(-WINDOW_MS <= u - up <= WINDOW_MS for u in ups.get(code, []))]
    if got == want and expected:
        checks.ok(not late, '%s: each down and up within %d ms of the timeline'
                  % (label, WINDOW_MS), late)


def check_pad(checks, device, timeline, options, connections, log):
    profile = PROFILES[device]
    first = connections[0]
    pad = first['']
    checks.ok(all(n.driver == profile['driver'] for c in connections for n in c.values()),
              'driver of every node: ' + profile['driver'])
    low, centre, high = profile['stick']
    for control, code in sorted(profile['axes'].items()):
        want = (0, profile['trigger']) if control in ('lt', 'rt') else (low, high)
        checks.ok(pad.abs.get(code, ())[:2] == want, '%s is %s, range %d to %d'
                  % (control, code, want[0], want[1]), pad.abs.get(code))
    if timeline in ('full', 'axes'):
        for control, code in sorted(profile['axes'].items()):
            fuzz = pad.abs.get(code, (0, 0, 0, 0))[2]
            if control in ('lt', 'rt'):
                def expected(ms, c=control):
                    return state_at(timeline, ms)[c] * profile['trigger']
                tolerance = 1 + fuzz
            else:
                def expected(ms, c=control):
                    v = state_at(timeline, ms)[c]
                    return centre + v * (centre - low if v < 0 else high - centre)
                tolerance = max(1, (high - low) // 8192) + fuzz
            events = axis_of(pad, code, 0)
            moving = any(state_at(timeline, ms)[control] for ms in range(0, 8000, 10))
            if not moving:
                checks.ok(all(v == centre for ms, v in events),
                          '%s %s stays at rest' % (control, code), events[:3])
                continue
            follow(checks, '%s %s' % (control, code), events, expected, tolerance)
            values = [v for ms, v in events]
            want = (0, profile['trigger']) if control in ('lt', 'rt') else (low, high)
            checks.ok(min(values) - want[0] <= tolerance and want[1] - max(values) <= tolerance
                      and abs(values[-1] - expected(1e9)) <= tolerance,
                      '%s %s reaches both ends and returns to rest' % (control, code),
                      (min(values), max(values), values[-1]))
            if fuzz:
                checks.note('%s %s: the kernel filters this axis with fuzz %d; it reported '
                            '%d to %d of %d to %d' % (control, code, fuzz, min(values),
                                                      max(values), want[0], want[1]))
    south = profile['keys']['south']
    order = [line.split()[5] for line in log
             if len(line.split()) > 5 and line.split()[4] == 'press' and 'skipped' not in line]
    skipped = [line.split()[5] for line in log if ' press ' in line and 'skipped' in line]
    if timeline == 'full':
        expected = [(south, 1000, 1100)]
        for control, at in (('l2', 5800), ('r2', 6800)):
            # A digital trigger bit is down for some part of its ramp.
            if control in profile['keys']:
                code = profile['keys'][control]
                keys = keys_of(pad, 0, at - WINDOW_MS, at + 1000 + WINDOW_MS)
                seen = [(c, v) for ms, c, v in keys if c == code]
                checks.ok(seen == [(code, 1), (code, 0)],
                          '%s digital bit is %s, down and up once inside its ramp'
                          % (control, code), seen)
        skip = {profile['keys'].get('l2'), profile['keys'].get('r2')} | set(profile.get('dpad', []))
        for index, name in enumerate(order):
            code = profile['keys'].get(name)
            if name == 'pad' and profile is SONY:
                continue
            expected.append((code or 'no-code-for-' + name, 7800 + 200 * index,
                             7950 + 200 * index))
        keys = [k for k in keys_of(pad, 0) if k[1] not in skip and k[1] != 'BTN_THUMB2']
        presses(checks, 'buttons in order', keys, expected)
        if skipped:
            checks.note('not in the report this driver reads: ' + ' '.join(skipped))
        if profile['hat'] or 'dpad' in profile:
            want = [(0, -1), (1, -1), (1, 0), (1, 1), (0, 1), (-1, 1), (-1, 0), (-1, -1), (0, 0)]
            got = []
            for slot in range(9):
                at = 4300 + 200 * slot
                if profile['hat']:
                    x = [v for ms, v in axis_of(pad, 'ABS_HAT0X', 0) if ms < at]
                    y = [v for ms, v in axis_of(pad, 'ABS_HAT0Y', 0) if ms < at]
                    got.append((x[-1] if x else 0, y[-1] if y else 0))
                else:
                    held = {}
                    for ms, code, value in keys_of(pad, 0, 0, at):
                        held[code] = value
                    up, right, down, left = (held.get(c, 0) for c in profile['dpad'])
                    got.append((right - left, down - up))
            checks.ok(got == want, 'd-pad: eight positions clockwise from up, 200 ms each, '
                      + ('as ABS_HAT0X and ABS_HAT0Y' if profile['hat'] else 'as BTN_DPAD keys'),
                      got)
        checks.ok(len(connections) == 2, 'two connections')
        if len(connections) == 2:
            gap = (connections[1][''].added - pad.added) * 1000
            gone = (min(n.deleted for n in first.values()) - pad.added) * 1000
            checks.ok(abs(gone - 17000) < 150 and abs(gap - 19000) < 50,
                      'nodes gone at 17000 ms and back at 19000 ms', (round(gone), round(gap)))
            presses(checks, 'gesture after the reconnect', keys_of(connections[1][''], 19000),
                    [(south, 19200, 19300)])
            same = all(a.info == b.info and a.event == b.event
                       for a, b in zip(sorted(connections[0].values(), key=lambda n: n.event),
                                       sorted(connections[1].values(), key=lambda n: n.event)))
            checks.ok(same, 'the reconnected nodes have the same event numbers, names, ids and '
                      'bits')
    elif timeline == 'axes':
        checks.ok(not keys_of(pad, 0), 'no key event in the axes timeline', keys_of(pad, 0)[:3])
        gone = (min(n.deleted for n in first.values()) - pad.added) * 1000
        checks.ok(abs(gone - 5000) < 150, 'nodes gone at 5000 ms', round(gone))
    elif timeline in ('hold', 'replug'):
        # A pad that was switched to its long report before the gesture
        # presses it there, where hid-generic decodes nothing.
        names = [line.split()[4] for line in log if len(line.split()) > 4]
        unread = (profile['driver'] == 'hid-generic' and 'switch' in names
                  and 'mark' in names[names.index('switch'):])
        if unread:
            rest = [e for e in pad.events if e[1] == 'KEY' or (e[0] - pad.added) * 1000 >= 900]
            checks.ok(not rest, 'no key event, and no event at all from 900 ms on: the '
                      'gesture is in the long report, which hid-generic does not decode',
                      rest[:3])
        for index, connection in enumerate([] if unread else connections):
            presses(checks, 'gesture of connection %d' % (index + 1),
                    keys_of(connection[''], 0), [(south, 1000, 1100)])
        if timeline == 'replug':
            starts = [round((c[''].added - pad.added) * 1000 / 50) * 50 for c in connections]
            lasted = [round((min(n.deleted for n in c.values()) - c[''].added) * 1000 / 50) * 50
                      for c in connections]
            checks.ok(starts == [4000 * i for i in range(len(starts))] and len(starts) >= 2
                      and all(span == 2000 for span in lasted),
                      '%d connections on the same descriptors, 2000 ms each, 4000 ms apart'
                      % len(starts), (starts, lasted))
    if 'pad' in order and profile is SONY:
        index = order.index('pad')
        presses(checks, 'pad click on the touchpad node',
                [k for k in keys_of(first[' Touchpad'], 0) if k[1] == 'BTN_LEFT'],
                [('BTN_LEFT', 7800 + 200 * index, 7950 + 200 * index)])
    if 'pad' in order and profile is STEAM:
        both = [c for ms, c, v in keys_of(pad, 0) if c in ('BTN_THUMB', 'BTN_THUMB2') and v]
        checks.ok(both == ['BTN_THUMB', 'BTN_THUMB2'], 'pad click presses both pads: BTN_THUMB '
                  'BTN_THUMB2', both)
    if timeline == 'full' and profile is SONY:
        check_touch(checks, first[' Touchpad'])
        check_motion(checks, first[' Motion Sensors'], *profile['motion'])
    if timeline == 'full' and profile is STEAM:
        check_motion(checks, first[' Motion Sensors'], 16 * 90, 16384, raw=True)
        left = axis_of(pad, 'ABS_HAT0X', 0)

        def expected(ms):
            if 11000 <= ms < 11960:
                return (min(ms - 11000, 480) / 480 * 0.8 - 0.4) * 2 * 32767
            if 12000 <= ms < 12960:
                t = ms - 12000
                return -(t if t < 480 else 960 - t) / 480 * 0.5 * 32767
            return 0
        follow(checks, 'left pad ABS_HAT0X', left, expected, 3 + pad.abs['ABS_HAT0X'][2])
        right = [v for ms, v in axis_of(pad, 'ABS_HAT1X', 0)]
        fuzz = pad.abs['ABS_HAT1X'][2]
        checks.ok(right and abs(max(right) - 16383) <= 3 + fuzz and abs(right[-1]) <= fuzz,
                  'right pad ABS_HAT1X goes half way and back to within its fuzz of 0',
                  (max(right or [0]), right[-1:]))
        if right and right[-1]:
            checks.note('the lifted pad writes 0; the kernel filter with fuzz %d leaves the '
                        'axis short of it' % fuzz)


def check_touch(checks, node):
    width, height = 1920, 942
    checks.ok(node.abs.get('ABS_MT_POSITION_X', ())[:2] == (0, width)
              and node.abs.get('ABS_MT_POSITION_Y', ())[:2] == (0, height),
              'touch surface is 0 to %d by 0 to %d' % (width, height))
    expected = [('BTN_TOUCH', 11000, 11960), ('BTN_TOOL_FINGER', 11000, 11960),
                ('BTN_TOUCH', 12000, 12960), ('BTN_TOOL_DOUBLETAP', 12000, 12960)]
    presses(checks, 'one finger, then two', keys_of(node, 0, 10900, 13100), expected)
    slot, by_slot, ids = 0, {0: [], 1: []}, []
    for at, kind, code, value in node.events:
        ms = (at - node.added) * 1000
        if code == 'ABS_MT_SLOT':
            slot = value
        elif code == 'ABS_MT_TRACKING_ID':
            ids.append((slot, value >= 0))
        elif code in ('ABS_MT_POSITION_X', 'ABS_MT_POSITION_Y') and ms < 17000:
            by_slot[slot].append((ms, code[-1], value))
    checks.ok(ids == [(0, True), (0, False), (0, True), (1, True), (0, False), (1, False)],
              'contacts: slot 0 down and up, then slots 0 and 1 down and up', ids)

    def x0(ms):
        if ms < 12000:
            return (100 + 800 * min(ms - 11000, 480) / 480) * (width - 1) / 1000
        t = ms - 12000
        return (500 - 250 * (t if t < 480 else 960 - t) / 480) * (width - 1) / 1000

    def y0(ms):
        if ms < 12000:
            return (500 - 400 * max(0, min(ms - 11480, 480)) / 480) * (height - 1) / 1000
        return 500 * (height - 1) / 1000

    def x1(ms):
        t = ms - 12000
        return (500 + 250 * (t if t < 480 else 960 - t) / 480) * (width - 1) / 1000
    follow(checks, 'slot 0 ABS_MT_POSITION_X', [(ms, v) for ms, a, v in by_slot[0] if a == 'X'],
           x0, 2)
    follow(checks, 'slot 0 ABS_MT_POSITION_Y', [(ms, v) for ms, a, v in by_slot[0] if a == 'Y'],
           y0, 2)
    follow(checks, 'slot 1 ABS_MT_POSITION_X', [(ms, v) for ms, a, v in by_slot[1] if a == 'X'],
           x1, 2)
    xs = [v for ms, a, v in by_slot[0] if a == 'X' and ms < 12000]
    checks.ok(xs and min(xs) == 191 and max(xs) == 1727,
              'one finger runs from 10 % to 90 % of the width: 191 to 1727', (min(xs), max(xs)))


def check_motion(checks, node, gyro_peak, one_g, raw=False):
    for index, name in enumerate('XYZ'):
        code = 'ABS_R' + name
        # The driver scales by a calibration of whole raw units, 16 to the
        # degree per second: allow two of them.
        tolerance = node.abs[code][2] + (2 if raw else 2 * gyro_peak // 1440)
        follow(checks, 'gyro %s' % code, axis_of(node, code, 0),
               lambda ms, i=index: motion_at(ms)[0][i] * gyro_peak, tolerance)
        code = 'ABS_' + name
        events = axis_of(node, code, 0)
        if index == 1:
            checks.ok(events and events[0][1] == one_g, 'accel ABS_Y at rest is %d, 1 g' % one_g,
                      events[:1])
        follow(checks, 'accel %s' % code, events,
               lambda ms, i=index: motion_at(ms)[1][i] * one_g,
               node.abs[code][2] + one_g // 512)
    stamps = [value for at, kind, code, value in node.events if code == 'MSC_TIMESTAMP']
    steps = sorted({(b - a) & 0xffffffff for a, b in zip(stamps, stamps[1:])})
    checks.ok(stamps and all(step % 4000 == 0 and step <= 16000 for step in steps),
              'MSC_TIMESTAMP advances by 4000 microseconds a report', steps[:6])


def by_slot(lines):
    """The devices of a hidraw listing in slot order."""
    blocks, tail = [], []
    for line in lines:
        if re.match(r'\| hidraw\d+ driver=', line):
            blocks.append([line])
        elif line.startswith('|   ') and blocks:
            blocks[-1].append(line)
        else:
            tail.append(line)
    blocks.sort(key=lambda block: [text for text in block if 'HID_PHYS=' in text])
    return [line for block in blocks for line in block] + tail


def outside(lines):
    """Log lines of a pad that are not between its connect and the end of
    its removal: an event of one device written under another's name."""
    up, out = set(), []
    for line in lines:
        fields = line.split()
        if len(fields) < 5 or fields[0] != 'L' or fields[2] == '-':
            continue
        slot, event = fields[2], fields[4]
        if event == 'connect':
            up.add(slot)
        elif event not in ('defer', 'error') and slot not in up:
            out.append(line)
        if event == 'removed':
            up.discard(slot)
    return out


def connections_of(section):
    """Groups the nodes of a section by slot, then by connection."""
    slots = {}
    for node in section.nodes:
        if not node.phys.startswith('pacific-padsim/'):
            continue
        slots.setdefault(node.phys, []).append(node)
    return slots


def main():
    if len(sys.argv) != 2:
        print('usage: check.py RAW-LOG', file=sys.stderr)
        return 2
    preamble, sections = parse(sys.argv[1])
    failed = 0
    for line in preamble:
        if not line.startswith('Linux version'):
            print(line)
    for section in sections:
        print()
        print('== ' + (' | '.join(section.modes) or 'no mode'))
        # Where two pads are up, which of them the kernel serves first is
        # not fixed: its lines, the log and the nodes are put in slot order.
        for line in sorted(section.kernel, key=lambda text: text.rsplit('/', 1)[-1]
                           if ' on pacific-padsim/' in text else ''):
            print('kernel: ' + scrub(line))
        log, stray, late, stops = [], [], [], []
        stopped = any(command.split()[0] == 'signal' for command, _ in section.steps)
        for command, results in section.steps:
            if command.split()[0] in ('at', 'wait', 'events'):
                continue
            print('step: ' + command)
            if command == 'hidraw-list':
                results = by_slot(results)
            if command == 'log':
                stray += outside(results)
                late += [line for line in results if ' late ms=' in line]
                results = sorted(results, key=lambda text: text.split()[2])
            if command.split()[0] == 'signal':
                stops += results
            for line in results:
                if line.startswith('L '):
                    fields = line.split()
                    # A stop comes when it comes, not at a timeline time.
                    timed = (len(fields) > 4 and fields[4] in TIMED
                             and not (stopped and fields[4] == 'disconnect'))
                    fields[1] = str(int(fields[1]) // 50 * 50) if timed else '*'
                    line = ' '.join(fields)
                    log.append(line)
                print('  ' + scrub(line[2:] if line.startswith('| ') else line))
        for line in section.watch:
            print('evread: ' + line)
        seen = {}
        several = len(connections_of(section)) > 1
        for node in sorted(section.nodes, key=lambda n: n.phys if several else ''):
            count = seen.setdefault((node.name, node.phys, tuple(node.info)), [])
            count.append(node)
            if len(count) == 1:
                print('node' if several else 'node %s' % node.event)
                for line in node.info:
                    print('  ' + scrub(line))
        checks = Checks()
        unexpected = [line for line in section.kernel if line.startswith('UNEXPECTED')]
        checks.ok(not unexpected, 'no fault or HID error in the kernel log', unexpected[:1])
        checks.ok(all(node.deleted for node in section.nodes if node.phys.startswith('pacific-')),
                  'every pad node was removed again')
        if any(command == 'log' for command, _ in section.steps):
            checks.ok(not stray, 'every log line of a pad lies between its connect and the end '
                      'of its removal', stray[:2])
            checks.ok(not late, 'no pad fell 100 ms behind its timeline', late[:2])
        if stops:
            checks.ok(all(re.search(r'padsim exited status=0x0000 ', line) for line in stops),
                      'told to stop, padsim removed its pads and exited with status 0', stops)
        slots = connections_of(section)
        pads = [mode.split(':') for line in section.modes[-1:] for mode in line.split()]
        if len(section.modes) == 1:
            checks.ok(len(slots) == len(pads), 'one group of nodes per pad of the mode line',
                      sorted(slots))
        for index, pad in enumerate(pads if len(section.modes) == 1 else []):
            device, timeline = pad[0], pad[1]
            options = pad[2].split(',') if len(pad) > 2 else []
            profile = PROFILES[device]
            nodes = slots.get('pacific-padsim/%d' % index, [])
            base = min((n.name for n in nodes), key=len, default='')
            connections = []
            for node in nodes:
                suffix = node.name[len(base):].replace(' (sim)', '')
                if node.name.startswith('Steam Controller Motion'):
                    suffix = ' Motion Sensors'
                if not connections or suffix in connections[-1]:
                    connections.append({})
                connections[-1][suffix] = node
            checks.lines.append('  pad %d %s: %s' % (index, device, timeline))
            complete = connections and all(sorted(c) == sorted(profile['nodes'])
                                           for c in connections)
            checks.ok(complete, 'nodes of each connection: '
                      + ', '.join(repr(s) if s else 'pad' for s in profile['nodes']),
                      [sorted(c) for c in connections])
            if complete and (len(pads) == 1 or timeline in ('hold', 'replug')):
                check_pad(checks, device, timeline, options, connections,
                          [line for line in log if line.split()[2] == str(index)])
            elif complete:
                # Beside another pad the pace is looked at: the kernel needs
                # a quarter of a second to remove a pad, and the player
                # must not stand still for the others meanwhile.
                control, first, last = (('lx', 1200, 2700) if timeline == 'full'
                                        else ('rx', 1000, 2500))
                code = profile['axes'][control]
                times = [ms for ms, v in axis_of(connections[0][''], code, 0)]
                gaps = [b - a for a, b in zip(times, times[1:]) if first <= a and b < last]
                checks.ok(len(gaps) >= 60 and max(gaps) < 70, 'the circle of %s %s, whose '
                          'steps are 23 ms apart, never stands still for three of them while '
                          'the other pad is removed' % (control, code), round(max(gaps or [0])))
        for line in checks.lines:
            print(line)
        failed += checks.failed
    print()
    print('checks failed: %d' % failed)
    return 1 if failed else 0


if __name__ == '__main__':
    sys.exit(main())
