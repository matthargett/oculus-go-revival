#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""Summarize memory-sample.sh logs, including probes embedded in larger traces."""
import argparse
import csv
from pathlib import Path
import re
import statistics
import sys


MEMORY = ("MemTotal", "MemAvailable", "MemFree", "Shmem", "AnonPages", "CmaFree")
EVENTS = ("allocstall", "compact_stall", "pgmajfault", "pswpin", "pswpout")
WATERMARKS = ("extra_free_kbytes", "min_free_kbytes")
DEMOS = ("vulkan", "gles", "dawn")


def pss_mib(tail):
    # Android 14 lists RSS before PSS. Old filtered logs lack the headers
    # but still list the same PID twice. Keep the final row for each PID.
    if "MEM_DONE" not in tail or "TIMED OUT" in tail:
        return {}
    if "Total RSS" in tail and "Total PSS" not in tail:
        return {}
    body = tail.split("MEM_PROCESSES")[-1].split("Total PSS")[-1].split("MEM_DONE")[0]
    apps = {}
    pattern = (r"(?m)^\s*([\d,]+)K: org\.gorevival\.(?:prism|xr14)"
               r"(?:\.(vulkan|gles|dawn))? \(pid (\d+)\b")
    for kb, name, pid in re.findall(pattern, body):
        apps[name or "vulkan", pid] = int(kb.replace(",", ""))
    return {name: round(sum(kb for (app, _), kb in apps.items() if app == name) / 1024, 1)
            for name, _ in apps}


def summarize(text):
    for record in text.split("MEM_BEGIN sdk=")[1:]:
        head, end, tail = record.partition("MEM_END")
        parts = re.split(r"MEM_TICK (\d+)\r?\n", head)
        if not end or parts[1::2] != list("01234"):
            raise ValueError("expected five ordered memory samples")
        rows = []
        for block in parts[2::2]:
            row = {k: int(v) for k, v in re.findall(r"(?m)^(\w+):?[ \t]+(\d+)\b", block)}
            row["time"] = float(block.split()[0])
            rows.append(row)
        values = {}
        for key in MEMORY:
            if all(key in row for row in rows):
                values[key] = round(statistics.median(row[key] for row in rows) / 1024, 1)
        if "MemAvailable" not in values:
            raise ValueError("missing MemAvailable")
        for key in EVENTS:
            if key in rows[-1] and key in rows[0]:
                values[key] = rows[-1][key] - rows[0][key]
        values.update(re.findall(r"(?m)^((?:extra|min)_free_kbytes)=(\d+)", tail))
        values.update(pss_mib(tail))
        yield [parts[0].strip(), rows[0]["time"], rows[-1]["time"],
               *(values.get(k, "") for k in MEMORY + WATERMARKS + EVENTS + DEMOS)]


if __name__ == "__main__":
    cli = argparse.ArgumentParser(description=__doc__)
    cli.add_argument("logs", type=Path, nargs="+")
    out = csv.writer(sys.stdout)
    out.writerow(["log", "sdk", "start_s", "end_s", *(k+"_MiB" for k in MEMORY), *WATERMARKS,
                  *("delta_"+k for k in EVENTS), *(k+"_PSS_MiB" for k in DEMOS)])
    for path in cli.parse_args().logs:
        try:
            records = list(summarize(path.read_text(errors="replace")))
            if not records:
                raise ValueError("no memory probe")
        except ValueError as error:
            cli.error(f"{path}: {error}")
        for row in records:
            out.writerow([path.name, *row])
