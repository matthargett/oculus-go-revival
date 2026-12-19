"""Check Khronos OpenXR CTS totals independently of Catch2 assertion counts."""
from pathlib import Path
import argparse
import csv
import re
import sys
import xml.etree.ElementTree as ET

DEFAULT = Path(__file__).with_name("group.txt")
EXPECTED = set("""
xrCreateInstance xrCreateSession xrCreateSwapchain xrEnumerateApiLayerProperties
xrEnumerateEnvironmentBlendModes xrEnumerateInstanceExtensionProperties xrGetInstanceProcAddr
xrGetInstanceProperties xrGetSystem xrGetSystemProperties xrLocateViews xrPathToString xrStringToPath
""".split())


def check(ok, message):
    if not ok:
        raise ValueError(message)


def filters(file):
    items = file.read_text().strip().split(",")
    check(all(re.fullmatch(r"xr[A-Za-z0-9_*]+", s) for s in items), "Invalid case filter")
    return items


def summarize(file, plugin, requested):
    root = ET.parse(file)
    suite = root.find("testsuite")
    check(suite is not None, "Missing testsuite")
    report = suite.find("{*}ctsConformanceReport")
    check(report is not None, "Missing CTS report")
    counts = report.find("{*}results")
    check(counts is not None, "Missing CTS totals")
    passed = int(counts.attrib["testSuccessCount"])
    failed = int(counts.attrib["testFailureCount"])
    graphics = suite.find(".//{*}graphicsPlugin")
    check(graphics is not None, "Missing graphics plugin")
    actual = graphics.attrib["value"].lower()
    if plugin:
        check(actual == plugin.lower(), f"Expected {plugin}, got {actual}")
    runtimes = {entry.text.strip() for entry in suite.findall(".//{*}runtimeName")}
    check(runtimes == {"Pacific XR (HyperXR)"}, f"Unexpected runtimes {runtimes}")
    applied = suite.find("properties/property[@name='filters']")
    check(applied is not None, "Missing test selectors")
    selected = next(csv.reader([applied.attrib["value"]]))
    check(requested == selected, f"Unexpected test selectors {selected}")
    names = set()
    bad = set()
    for test in suite.findall("testcase"):
        name = test.attrib["name"]
        group = name.partition("/")[0]
        names.add(group)
        for issue in test.findall("failure") + test.findall("error"):
            bad.add(group)
            print(name, " ".join(issue.itertext()).strip()[:720])
    print(f"{actual}  Passed {passed}, failed {failed}, top-level cases {len(names)}")
    check(passed + failed == len(names) > 0, "CTS totals disagree with top-level cases")
    check(failed == len(bad), f"Expected {failed} failing cases, found {len(bad)}")
    if requested == filters(DEFAULT):
        check(names == EXPECTED, f"Incomplete or changed default subset, missing {sorted(EXPECTED-names)}, "
                                 f"extra {sorted(names-EXPECTED)}")
    return int(failed != 0)


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("xml", type=Path, nargs="?")
    parser.add_argument("--plugin")
    parser.add_argument("--group", type=Path, default=DEFAULT)
    parser.add_argument("--args", action="store_true")
    args = parser.parse_args()
    try:
        requested = filters(args.group)
        if args.args:
            # Android am --esa expects escaped commas for a single Catch2 selector.
            print(r"\,".join(requested))
            return 0
        if not args.xml:
            parser.error("Please supply an XML result")
        return summarize(args.xml, args.plugin, requested)
    except (OSError, ET.ParseError, ValueError, KeyError, StopIteration) as exc:
        print(f"Invalid or incomplete CTS report or group — {exc}", file=sys.stderr)
        return 2


if __name__ == "__main__":
    raise SystemExit(main())
