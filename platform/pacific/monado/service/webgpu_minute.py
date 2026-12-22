#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Compare a single WebGPU benchmark minute with the matching Monado window."""
import argparse
import json
import math
from pathlib import Path
from audit import audit
from timing import read_log, stats


def queue_depth(data):
    base = "diagnostic-lod-benchmark-1-bundle-original-"
    variant = data.get("variant", "")
    limit = next((n for key, n in (("two", 2), ("three", 3))
                  if variant.startswith(base + key + "-")), None)
    peak = data.get("packed", {}).get("timing", {}).get("peak")
    if limit is None or type(peak) is not int or not 1 <= peak <= limit:
        raise ValueError("missing or invalid observed JavaScript queue depth")
    return dict(limit=limit, peak=peak)


def read_sample(text, samples=4):
    prefix = " control-only webgpu/input-selection-benchmark.html "
    rows = [json.loads(line.partition(prefix)[2]) for line in text.splitlines() if prefix in line]
    if len(rows) != 1:
        raise ValueError("supply a single CDP benchmark invocation")
    data = rows[0]
    queue_depth(data)
    if samples not in (1, 4) or data.get("msaa") is not (samples == 4) or (
            "-aa1-" in data["variant"]) != (samples == 1):
        raise ValueError("sample count must match the requested variant and live checkbox")
    if (not data["variant"].endswith("-60s") or not data.get("ripple")
            or data.get("packed", {}).get("target") != [1280, 1440, 2]):
        raise ValueError("expected a native bounded bundle minute with ripple")
    return data


def rates(data):
    m = data["minute"]
    windows = m["windows"]
    if not 1 <= len(windows) <= 6 or not m["ordered"]:
        raise ValueError("no ordered intervals")
    for w in [*windows, m["total"]]:
        for ms, rate in (("ms", "fps"), ("wallMs", "wallFps")):
            if not (w["frames"] > 0 and math.isfinite(w[ms]) and w[ms] > 0 and
                    math.isclose(1000 * w["frames"] / w[ms], w[rate], rel_tol=1e-7)):
                raise ValueError("inconsistent time or count")
    for key in ("frames", "ms", "wallMs"):
        if not math.isclose(sum(w[key] for w in windows), m["total"][key], rel_tol=1e-8):
            raise ValueError("inconsistent window totals")
    complete = bool(len(windows) == 6 and m["total"]["ms"] >= 60000 and
                    m["complete"] and data["checks"].get("minute") and
                    data["checks"].get("ok") and not data.get("cutoff"))
    all37 = complete and all(min(w["fps"], w["wallFps"]) >= 37 for w in windows)
    return dict(variant=data["variant"], samples=4 if data["msaa"] else 1,
                queue=queue_depth(data), complete=complete,
                all37=all37, total=m["total"], windows=windows)


def compare(data, log, surface, window):
    # The browser and compositor measure different timelines. Compare a
    # complete app minute to the final 60 s of source updates in that session.
    # A partial or cancelled session has no reliable endpoint for this join.
    result = rates(data)
    if not result["complete"]:
        return result
    groups, _, _ = read_log(log)
    rows = [w for k, _, group in groups if k == window for w in group
            if w.layers and w.source and w.ok]
    if not rows:
        raise ValueError("no active rows in selected window")
    end = next(w.pose for w in rows if w.source == rows[-1].source)
    start = end - 60_000_000_000
    if rows[0].pose > start:
        raise ValueError("less than a minute of source updates")
    active = [w for w in rows if start <= w.pose <= end]
    samples = [x for x in audit(log, surface, 0, start, end) if x["window"] == window]
    if len(samples) != 1:
        raise ValueError("no unambiguous match to display timestamps")
    result.update(start_ns=start, end_ns=end, display=samples[0], warps=sum(bool(w.warp) for w in active),
                  tracked=sum(bool(w.tracked) for w in active), gpu_ms=stats(w.gpu for w in active))
    return result


if __name__ == "__main__":
    p = argparse.ArgumentParser(description=__doc__)
    for name in ("cdp", "runtime", "surface"):
        p.add_argument(name, type=Path)
    p.add_argument("--window", type=int, required=True, help="window number from timing.py")
    p.add_argument("--samples", type=int, choices=(1, 4), default=4,
                   help="require 4× MSAA by default, or deliberately assess PACIFIC_AA=1")
    opt = p.parse_args()
    print(json.dumps(compare(read_sample(opt.cdp.read_text(), opt.samples), opt.runtime.read_text(errors="replace"),
                             opt.surface.read_text(errors="replace"), opt.window), allow_nan=False, indent=2))
