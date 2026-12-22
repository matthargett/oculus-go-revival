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


def guest_cases(plugin, requested):
    check(plugin in ("OpenGLES", "Vulkan", "Vulkan2"), "Select the expected Android 14 graphics plugin")
    check(requested and len(set(requested)) == len(requested) and
          all(re.fullmatch(r"xr[A-Za-z0-9_]+", s) for s in requested),
          "Guest groups require distinct, exact case names")


def guest_script(plugin, requested):
    guest_cases(plugin, requested)
    template = Path(__file__).with_name("guest") / "run.sh.in"
    return template.read_text().replace("@CASES@", r"\,".join(requested)).replace("@PLUGIN@", plugin)


def summarize(file, plugin, requested, guest=False):
    if guest:
        guest_cases(plugin, requested)
        text = file.read_text()
        check(text.count("BEGIN_XML") == text.count("END_XML") == 1, "Expected one guest report")
        _, data = text.split("BEGIN_XML", 1)
        xml, end, _ = data.partition("END_XML")
        check(end and xml.strip(), "Missing guest report XML")
        root = ET.fromstring(xml.strip())
        check(root.tag == "testsuites" and len(root.findall("testsuite")) == 1,
              "Expected a single CTS suite")
    else:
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
    runtimes = {(entry.text or "").strip() for entry in suite.findall(".//{*}runtimeName")}
    expected_runtime = "Pacific XR 14 (BMI055 diagnostic)" if guest else "Pacific XR (HyperXR)"
    check(runtimes == {expected_runtime}, f"Unexpected runtimes {runtimes}")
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
    check(passed + failed == len(names) > 0, "CTS totals disagree with top-level cases")
    check(failed == len(bad), f"Expected {failed} failing cases, found {len(bad)}")
    if guest:
        expected = set(requested)
        check(names == expected, f"Incomplete guest subset, missing {sorted(expected-names)}, "
                                 f"extra {sorted(names-expected)}")
    elif requested == filters(DEFAULT):
        check(names == EXPECTED, f"Incomplete or changed default subset, missing {sorted(EXPECTED-names)}, "
                                 f"extra {sorted(names-EXPECTED)}")
    print(f"{actual}  Passed {passed}, failed {failed}, top-level cases {len(names)}")
    return int(failed != 0)


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("xml", type=Path, nargs="?")
    parser.add_argument("--plugin")
    parser.add_argument("--group", type=Path, default=DEFAULT)
    mode = parser.add_mutually_exclusive_group()
    mode.add_argument("--guest-script", action="store_true",
                      help="print a launcher script for the RAM guest, without installing anything")
    mode.add_argument("--guest", action="store_true",
                      help="check an Android 14 BEGIN_XML/END_XML guest timeline with exact case names")
    mode.add_argument("--args", action="store_true")
    args = parser.parse_args()
    try:
        requested = filters(args.group)
        if args.guest_script:
            print(guest_script(args.plugin, requested), end="")
            return 0
        if args.args:
            # Android am --esa expects escaped commas for a single Catch2 selector.
            print(r"\,".join(requested))
            return 0
        if not args.xml:
            parser.error("Please supply an XML result")
        return summarize(args.xml, args.plugin, requested, args.guest)
    except (OSError, ET.ParseError, ValueError, KeyError, StopIteration) as exc:
        print(f"Invalid or incomplete CTS report or group — {exc}", file=sys.stderr)
        return 2


if __name__ == "__main__":
    raise SystemExit(main())
