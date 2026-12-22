#!/usr/bin/env python3
# SPDX-License-Identifier: BSD-3-Clause
"""Summarize private CDP logs without inferring physical display or input success."""
from collections import Counter, defaultdict
from pathlib import Path
import argparse
import json
import re


def results(log):
    # Early captures put control state and the polyfill warning only in
    # adjacent records. Never carry that state across pages or files.
    current, button, polyfill = None, None, False
    for line in log.splitlines():
        detected = re.match(r"^\d\d:\d\d:\d\d\.\d{3} (start|button|console|result) (.*)$", line)
        if not detected:
            continue
        kind, text = detected.groups()
        if kind == "start":
            current, button, polyfill = text, None, False
        elif kind == "button" and text.startswith("{"):
            button = json.loads(text)
        elif kind == "console" and "Injected Layers Polyfill" in text:
            polyfill = True
        elif kind == "result":
            page, payload = text.split(" ", 1)
            data = json.loads(payload)
            if not isinstance(data, dict) or not isinstance(data.get("sessions", []), list):
                raise ValueError("Malformed report for " + page)
            if current == page and button:
                data.setdefault("button", button)
            if current == page and polyfill:
                data["polyfill"] = True
            yield page, data
            current, button, polyfill = None, None, False


def relevant(page, report):
    mode = "inline" if page == "inline-stereo.html" else "immersive-vr"
    sessions = [s for s in report.get("sessions", []) if s.get("mode") == mode]
    if report.get("variant") == "tracking":
        sessions = [s for s in sessions if "local" in (s.get("required") or [])]
    return mode, sessions[-1] if sessions else None


def summary(page, report):
    if "sessions" not in report:
        return "no-observer"
    if report.get("cutoff"):
        return "cutoff"
    mode, session = relevant(page, report)
    if session is None:
        control = report.get("button") or {}
        reason = " ".join([control.get("label", ""), control.get("status", ""), report.get("text", "")])
        if control.get("hidden") or report.get("visible") is False:
            return "hidden-no-request"
        if mode == "immersive-vr":
            if "Multiview Unsupported" in reason:
                return "sample-multiview-gate"
            if "NO_SUPPORTED_STREAMS" in reason or "no supported streams" in reason:
                return "media-no-supported-streams"
            if page == "webgpu/media-layer-sample.html" and report.get("mediaBinding") is False:
                return "media-binding-unavailable"
            if control.get("noButton"):
                return "no-control"
            if control.get("ready") is False:
                return "control-unavailable"
            if not report.get("activations") and report.get("activation", "none") == "none":
                return "no-activation-or-vr-request"
        return "no-" + mode + "-request"
    status = session.get("status")
    if status == "rejected":
        err = re.match(r"^(\w+Error):", session.get("error", ""))
        return "rejected-" + (err[1] if err else "unknown")
    if status == "requested":
        return "request-pending"
    if status not in ("started", "ended"):
        return "unknown-session-state"
    if re.search(r"binding\.create(?:Quad|Cylinder|Cube|Equirect)Layer is not a function", report.get("text", "")):
        return "binding-method-unavailable"
    if not session.get("completed"):
        return mode + "-no-completed-callback"
    if report.get("compatibility", {}).get("errors"):
        return "projection-compat-errors"
    if report.get("errors") or session.get("callbacks", 0) > session["completed"]:
        return "callback-with-errors"
    if mode == "inline":
        return "inline-callback"
    if not session.get("stereo"):
        return "vr-callback-no-stereo-pose"
    if report.get("compatibility"):
        return "projection-compat-stereo-pose"
    if session.get("maxLayers", 0) >= 2:
        return "stereo-pose-and-multiple-layers"
    return "stereo-pose"


def page_result(page, report):
    text = report.get("text", "")
    _, s = relevant(page, report)
    usable = (s and s.get("status") in ("started", "ended") and s.get("completed")
              and s.get("callbacks", 0) <= s["completed"] and not report.get("cutoff")
              and not report.get("errors") and not report.get("compatibility", {}).get("errors"))
    if page in {"webgpu/input-selection-benchmark.html", "layers-samples/input-selection-spacewarp.html"}:
        if "Benchmark failed" in text or "Benchmark cancelled" in text:
            return "benchmark failed or cancelled"
        outcome = re.search(r"Benchmark result: (?:fewer than )?\d+ shapes held [\d.]+ fps\."
                            r"(?: \d+ shapes measured [\d.]+ fps\.)?", text)
        return outcome[0] if outcome and usable else "no benchmark result"
    if page == "layers-samples/destroy-layer.html":
        outcome = re.search(r"Destroy test complete: \d+ passed, \d+ failed\.", text)
        return outcome[0] if outcome and usable else "no destroy result"
    if page in {"webgpu/" + shape + "-layer.html" for shape in ("quad", "cylinder", "cube", "equirect")}:
        if usable and re.search(r"Pass: \w+ layer rendered and needsRedraw cleared\.", text):
            return "sample reports redraw cleared"
        return "no redraw confirmation"
    return ""


def evidence(page, report):
    _, s = relevant(page, report)
    fields = ("status", "required", "features", "callbacks", "completed", "stereo", "maxLayers", "inputs", "select")
    details = {k: s[k] for k in fields if s and k in s}
    for key in ("activation", "activations", "cutoff", "mediaBinding", "polyfill", "frameRate", "compatibility"):
        if key in report:
            details[key] = report[key]
    details["errors"] = len(report.get("errors", []))
    details["created"] = sorted(set(report.get("layers", [])))
    return json.dumps(details, sort_keys=True, separators=(",", ":"))


def inventory(pages, logs):
    counts = Counter()
    records = defaultdict(list)
    labels = set(pages)
    for name, log in logs:
        for page, data in results(log):
            if page == "probe.html":
                continue
            if page not in labels:
                raise ValueError("Page absent from selected inventory " + page)
            variant = data.get("variant", "unrecorded")
            records[page].append((name, summary(page, data), page_result(page, data), variant, evidence(page, data)))
    for page in pages:
        if not records.get(page):
            counts["no-result"] += 1
            yield page, "-", "no-result", "", "", ""
        else:
            for name, label, detail, variant, facts in records[page]:
                counts[label] += 1
                yield page, name, label, detail, variant, facts
    yield (f"# {len(records)}/{len(pages)} pages with report", "", "attempts including repeats or missing page",
           json.dumps(counts, sort_keys=True), "", "")


if __name__ == "__main__":
    cli = argparse.ArgumentParser(description=__doc__)
    cli.add_argument("logs", type=Path, nargs="+")
    args = cli.parse_args()
    pages = Path(__file__).with_name("pages.txt").read_text().splitlines()
    for row in inventory(pages, ((f.name, f.read_text()) for f in args.logs)):
        print(*row, sep="\t")
