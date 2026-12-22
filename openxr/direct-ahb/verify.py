# SPDX-License-Identifier: GPL-3.0-only
"""Verify DirectAHB negative checks, stereo aliases, fence counts and panel markers."""
import argparse
import json
from pathlib import Path
import re
import struct


def require(ok, message):
    if not ok:
        raise ValueError(message)


def panel(data):
    require(len(data) == 16 + 2560 * 1440 * 4, "bad screencap length")
    require(struct.unpack_from("<3I", data) == (2560, 1440, 1), "bad RGBA8888 header")
    markers = set()
    probes = 0
    # Stay inside each optically warped swatch, away from the RGB fringing.
    for eye, center in enumerate((640, 1920)):
        bg = b"\xff\xff\0\xff" if eye else b"\0\xff\xff\xff"
        black = b"\0\0\0\xff"
        for x in (center-64, center, center+64):
            for y in (210, 305, 350, 395, 480, 720, 910, 1032, 1160):
                offset = 16 + 4 * (y * 2560 + x)
                rgba = data[offset:offset+4]
                if y == 1032:
                    palette = (bytes((0, 255*eye, 255, 255)), bytes((255, 255*eye, 0, 255)))
                    require(rgba in palette, f"invalid lower marker eye={eye}, x={x}")
                    markers.add(palette.index(rgba))
                else:
                    expected = black if y == 395 or (eye and y == 305) else bg
                    require(rgba == expected, f"incorrect eye={eye}, x={x}, y={y}")
                probes += 1
    require(len(markers) == 1, "eyes disagree about marker phase")
    return dict(panel_marker=markers.pop(), panel_probes=probes)


def log_report(text, mode, check):
    def matches(pattern):
        return re.findall("DirectAHB " + pattern, text)

    def one(pattern):
        m = matches(pattern)
        require(len(m) == 1, f"expected one {pattern}")
        return m[0]

    require(not matches(r"(?:failed|mismatch|application stopped)"), "client reported a failure")
    one(rf"enumerated=\d+ version=1 check={check}\b")
    count, producer = one(r"active=2560x1440 slots=(\d+) format=35907 (?:producer|contexts)=(\w+)")
    count = int(count)
    require(2 <= count <= 8, "wrong slot count")
    require(producer == {"vk": "vulkan", "gl": "unshared"}[mode], "wrong producer")
    one("negative=6 passed")
    slots = matches(r"slot=(\d+) id=(\d+) texture=(\d+) size=2560x1440 layers=1 format=1 usage=(0x[\da-f]+)")
    require(len(slots) == count, "missing slot")
    require({int(x[0]) for x in slots} == set(range(count)), "wrong indices")
    for key in (1, 2):
        require(len({int(x[key]) for x in slots}) == count, "duplicate AHB or GL identity")
    for row in slots:
        require(int(row[3], 16) & 0x4300 == 0x300, "bad AHB usage")
    begin, end, intervals, fps = one(r"window=(\d+),(\d+) intervals=(\d+) fps=([\d.]+) check=" + str(check))
    duration = (int(end) - int(begin)) * 1e-9
    require(duration >= (5 if check else 10), "short window")
    require(int(intervals) > 0 and abs(float(fps) - int(intervals)/duration) < .00051,
            "bad frame rate")
    frames, verified, fences = map(int, one(r"closed frames=(\d+) verified=(\d+) fences=(\d+)"))
    require(frames > int(intervals) and fences == frames*2, "missing fence transfer")
    require(verified == check*frames, "wrong verification count")
    rows = matches(r"aliased frame=(\d+) slot=(\d+) marker=(\d+) left=00ffff right=ffff00")
    expected = list(range(26)) + list(range(90, frames, 90)) if check else []
    require([int(row[0]) for row in rows] == expected, "missing sampled frame")
    for frame, slot, bit in rows:
        require(int(bit) == (int(frame)//12) % 2 and int(slot) < count, "bad marker")
    if check:
        for i in range(count):
            require({b for _, s, b in rows if int(s) == i} == {"0", "1"}, "stale slot")
    report = dict(start_ns=int(begin), end_ns=int(end), fps=float(fps), frames=frames,
                  verified=verified, transfers=fences, slots=count)
    if mode == "vk":
        one(r"gpu=.+ api=[0-9a-f]+ sync_fd=3\b")
        imports = matches(r"import format=37 features=([a-f\d]+) types=([a-f\d]+) bytes=(\d+)")
        require(len(imports) == count, "expected one Vulkan import per slot")
        for features, types, size in imports:
            require(int(features,16) & 0x80 and int(types,16) and int(size) >= 2560*1440*4,
                    "bad Vulkan import")
        reuses, stalls, signaled = map(int, one(r"vulkan reuses=(\d+) stalled=(\d+) already_signaled=(\d+)"))
        require(reuses == frames-count and stalls <= reuses and signaled <= frames,
                "incorrect reuses or fence count")
        report.update(reuse_stalls=stalls, already_signaled=signaled)
    return report


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("mode", choices=["vk", "gl"])
    parser.add_argument("check_log", type=Path)
    parser.add_argument("panel", type=Path)
    parser.add_argument("time_log", type=Path)
    args = parser.parse_args()
    print(json.dumps(dict(mode=args.mode,
                          check=log_report(args.check_log.read_text(errors="replace"), args.mode, 1),
                          time=log_report(args.time_log.read_text(errors="replace"), args.mode, 0),
                          **panel(args.panel.read_bytes())), indent=2))


if __name__ == "__main__":
    main()
