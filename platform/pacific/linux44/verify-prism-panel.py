#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""Offline Pacific Prism scanout check. Supply the folder containing all 12 apk-* logs."""
import argparse
from pathlib import Path
import re

RENDERERS = ("vulkan", "gles", "dawn-gles")
PAIR = r"([0-9a-f]{8})/([0-9a-f]{8})"


def require(ok, message):
    if not ok:
        raise ValueError(message)


def scan(lines, hz, mesh):
    def fields(i, pattern):
        m = re.fullmatch(pattern, lines[i])
        require(m, f"unexpected record at line {i+1}")
        return m.groups()

    require(len(lines) in (13, 14), "missing or extra records")
    mode = "v6-rgb" if mesh else "raw"
    a, b, changed, l, r = fields(0, r"source P6 1280x1440x2 top_down=" + PAIR +
                                r" diff=(\d+) lit=(\d+)/(\d+) optics=" + mode)
    require(a != b and 1843 < int(changed) <= 1843200 and
            all(921600 < int(n) <= 1843200 for n in (l, r)), "dark or duplicate eyes")
    fields(1, r"initial power=0 brightness=\d+")
    fields(2, "fb 1440x2560 virt=1440x5120 stride=5760 bytes=29491200 bpp=32 rgba=0/8/16/24")
    sig = []
    first_page = None
    for i, quadrant in enumerate((0, 1, 2, 3, 4, 0)):
        page, x, y = fields(i+3, f"pattern hz={hz} quadrant={quadrant} page=([01]) DSI=" + PAIR)
        if i == 0:
            first_page = int(page)
        require(int(page) == (first_page ^ (i & 1)), "missing page flip")
        require(int(x, 16) and int(y, 16), "zero link signature")
        sig.append((x, y))
    require(sig[0] == sig[-1], "base frame did not return")
    for link in (0, 1):
        slots = (1+2*link, 2+2*link)
        require(len({sig[k][link] for k in (0, *slots)}) == 3, "missing eye response")
        require(all(sig[k][1-link] == sig[0][1-link] for k in slots), "other link changed")
    rate, lo, hi = map(int, fields(9, f"vsync requested={hz} attribute={hz} n=90 " +
                       r"mHz=(\d+) range_us=(\d+)\.\.(\d+) outside5pct=0 duty=10 backlight=100"))
    require(abs(rate-hz*1000) < 500 and 950000 <= lo*hz <= hi*hz <= 1050000 and
            lo <= 1e9/rate <= hi+2, "cadence mismatch")
    fields(10, "challenge left/right x DSI0/DSI1=PASS")
    fields(11, "restore rate=(60|72) power=0 brightness=0 status=1 signal=0")
    fields(12, f"Prism physical {hz} PASS")
    if len(lines) == 14:
        fields(13, "result=0")
    return (a, b, changed, l, r), sig[0], rate, lo, hi


def verify(data):
    inputs = set()
    rates = {60: [], 72: []}
    for name in RENDERERS:
        source = None
        for hz in rates:
            raw = None
            for mesh in (False, True):
                key = f"apk-{name}-{hz}" + ("mesh" if mesh else "")
                try:
                    values, base, rate, lo, hi = scan(data[key], hz, mesh)
                    require(source is None or source == values, "source changed between runs")
                    require(raw is None or all(x != y for x, y in zip(raw, base)),
                            "mesh did not change both links")
                except ValueError as e:
                    raise ValueError(f"{key}: {e}") from e
                source, raw = values, base
                rates[hz].append((rate, lo, hi))
        inputs.add(source[:2])
    require(len(inputs) == 3, "repeated input across renderers")
    return rates


def fixture(names):
    """Synthetic host-only checks for contributors without a Pacific."""
    result = {}
    for name in names:
        hz = 60 if "-60" in name else 72
        mesh = name.endswith("mesh")
        source = 1+RENDERERS.index(name[4:name.rfind("-")])
        mode = "v6-rgb" if mesh else "raw"
        period = 1000000 // hz
        lines = [f"source P6 1280x1440x2 top_down={source:08x}/00000004 diff=12345 "
                 f"lit=1843200/1843200 optics={mode}",
                 "initial power=0 brightness=0",
                 "fb 1440x2560 virt=1440x5120 stride=5760 bytes=29491200 bpp=32 rgba=0/8/16/24"]
        for k in range(6):
            x, y = (4, 5) if mesh else (1, 2)
            if k in (1, 2):
                x += k
            if k in (3, 4):
                y += k
            lines.append(f"pattern hz={hz} quadrant={k%5} page={k%2} DSI={x:08x}/{y:08x}")
        lines += [f"vsync requested={hz} attribute={hz} n=90 mHz={hz*1000} "
                  f"range_us={period}..{period+1} outside5pct=0 duty=10 backlight=100",
                  "challenge left/right x DSI0/DSI1=PASS",
                  "restore rate=72 power=0 brightness=0 status=1 signal=0",
                  f"Prism physical {hz} PASS", "result=0"]
        result[name] = lines
    return result


def negative_tests(data):
    key = "apk-gles-60"
    lines = data[key]
    for i, text in ((0, lines[0].replace("raw", "v6-rgb")),
                    (4, lines[4].replace("page=1", "page=0") if "page=1" in lines[4]
                     else lines[4].replace("page=0", "page=1")),
                    (4, lines[4].split("DSI=")[0] + "DSI=" + lines[3].split("DSI=")[1]),
                    (5, lines[5][:-8] + lines[6][-8:]),
                    (8, lines[8][:-8] + lines[7][-8:]),
                    (9, lines[9].replace("outside5pct=0", "outside5pct=1")),
                    (11, lines[11].replace("power=0", "power=1"))):
        copy = lines[:]
        copy[i] = text
        try:
            verify({**data, key: copy})
        except ValueError:
            continue
        raise ValueError(f"mutation at line {i+1} accepted")
    print("Rejected wrong optics, page, MISR, timing and shutdown records")


if __name__ == "__main__":
    cli = argparse.ArgumentParser(description=__doc__)
    cli.add_argument("directory", type=Path, nargs="?", help="omit with --self-test for synthetic data")
    cli.add_argument("--self-test", action="store_true", help="also inject faults into in-memory copies")
    args = cli.parse_args()
    try:
        names = [f"apk-{name}-{hz}{mode}" for name in RENDERERS
                 for hz in (60, 72) for mode in ("", "mesh")]
        if args.directory:
            logs = {k: (args.directory/k).read_text(encoding="ascii").splitlines() for k in names}
        elif args.self_test:
            logs = fixture(names)
            print("Synthetic test data only. No device measurements.")
        else:
            cli.error("supply a measurement directory or use --self-test")
        summaries = verify(logs)
        for hz, samples in summaries.items() if args.directory else ():
            rates, lo, hi = zip(*samples)
            print(f"{hz} Hz: {len(samples)} runs, {min(rates)/1000:.3f}–{max(rates)/1000:.3f} Hz, "
                  f"{min(lo)}–{max(hi)} us, 540 intervals")
        if args.self_test:
            negative_tests(logs)
    except (OSError, ValueError) as error:
        cli.error(str(error))
