# SPDX-License-Identifier: GPL-2.0-only
"""Align system headroom with a single active interval per app in one RAM trial."""
import argparse
import csv
from pathlib import Path
import re
import statistics
import sys

FIELDS = ("MemAvailable", "MemFree", "Shmem", "Buffers", "Cached", "CmaFree")
VM = ("pgmajfault", "allocstall", "compact_stall", "pgscan_direct_normal", "pswpin", "pswpout")
APPS = ("home", "vulkan", "gles", "dawn", "cinema")


def counters(text, fields):
    rows = []
    for line in text.splitlines():
        if not line:
            continue
        t = float(line.split()[0])
        data = {k: int(v) for k, v in re.findall(r"(\w+):(\d+)", line)}
        if not all(k in data for k in fields):
            raise ValueError(f"missing counter at {t}")
        if rows and t <= rows[-1][0]:
            raise ValueError(f"non-increasing uptime at {t}")
        rows.append((t, data))
    if not rows:
        raise ValueError("empty sample log")
    return rows


def window(text, cinema=False):
    if cinema:
        first = re.findall(r"^PacificCinema movie first open_ns=(\d+) .* rendered_us=(\d+)", text, re.M)
        last = re.findall(r"^PacificCinema movie last .* rendered_us=(\d+)", text, re.M)
        if len(first) != 1 or len(last) != 1 or not re.search(
                r"^PacificCinema CODEC_COMPLETE direct .*exact_callbacks=true", text, re.M):
            raise ValueError("need one complete direct Cinema interval")
        base = int(first[0][0]) / 1e9
        start = base + int(first[0][1]) / 1e6
        end = base + int(last[0]) / 1e6
    else:
        markers = re.findall(r"^BEGIN_(?:PMU|TEST)$", text, re.M)
        if len(markers) != 1:
            raise ValueError("need one BEGIN_PMU or BEGIN_TEST marker")
        body = text.partition(markers[0])[2].partition("MEM_BEGIN")[0]
        stamps = re.findall(r"^(\d+\.\d+)[ \t]+\d+\.\d+[ \t]*$", body, re.M)
        if len(stamps) != 2:
            raise ValueError("need start and end uptime")
        start, end = map(float, stamps)
    if not 0 < start < end:
        raise ValueError("invalid activity timing")
    return start, end


def host_requests(marker, log):
    origin = re.findall(r"\[\s*([\d.]+)\] pacific-fw: host backing pid=\d+", marker)
    if len(origin) != 1:
        raise ValueError("missing or ambiguous host clock origin")
    offset = float(origin[0])
    times = []
    for t, count in re.findall(r"^([\d.]+) chunk=\d+ requests=(\d+) ", log, re.M):
        if int(count) != len(times) + 1:
            raise ValueError("host log sequence gap")
        at = offset + float(t)
        if times and at < times[-1]:
            raise ValueError("host timestamps went backward")
        times.append(at)
    if not times or not re.search(rf"^stopped {len(times)} \d+ \d+\s*\Z", log, re.M):
        raise ValueError("incomplete host log")
    return times


def measure(app, start, end, memory, vm, host=None):
    active = [(t, data) for t, data in memory if start <= t <= end]
    points = [start] + [t for t, _ in active] + [end]
    out = dict(app=app, start_s=round(start, 3), end_s=round(end, 3), samples=len(active),
               largest_gap_s=round(max(b - a for a, b in zip(points, points[1:])), 3))
    for name in FIELDS:
        vals = [r[name] for _, r in active]
        out[name + "_median_MiB"] = round(statistics.median(vals) / 1024, 1) if vals else ""
        out[name + "_min_MiB"] = round(min(vals) / 1024, 1) if vals else ""
    left = next((p for p in reversed(vm) if p[0] <= start), None)
    right = next((p for p in vm if p[0] >= end), None)
    if not left or not right:
        raise ValueError(f"{app} missing VM counter brackets")
    out.update(vm_from_s=left[0], vm_to_s=right[0])
    for name in VM:
        delta = right[1][name] - left[1][name]
        if delta < 0:
            raise ValueError("VM counter reset")
        out["bracket_" + name] = delta
    out["host_reads"] = "" if host is None else sum(start <= t <= end for t in host)
    out["host_reads_with_margin"] = "" if host is None else sum(start-.5 <= t <= end+.5 for t in host)
    return out


def trial(path):
    memory = counters((path / "pressure").read_text(), FIELDS)
    vm = counters((path / "vm").read_text(), VM)
    host = None
    if (path / "host.log").exists() or (path / "host-epoch").exists():
        host = host_requests((path / "host-epoch").read_text(), (path / "host.log").read_text())
    rows = []
    for app in APPS:
        src = path / ("cinema.log" if app == "cinema" else "timeline-" + app)
        if src.exists():
            start, end = window(src.read_text(errors="replace"), app == "cinema")
            rows.append(dict(trial=path.name, **measure(app, start, end, memory, vm, host)))
    if not rows:
        raise ValueError("no activity logs")
    return rows


if __name__ == "__main__":
    cli = argparse.ArgumentParser(description=__doc__)
    cli.add_argument("directories", nargs="+", type=Path)
    args = cli.parse_args()
    try:
        rows = [r for directory in args.directories for r in trial(directory)]
    except (ValueError, OSError) as exc:
        cli.error(str(exc))
    writer = csv.DictWriter(sys.stdout, rows[0].keys())
    writer.writeheader()
    writer.writerows(rows)
