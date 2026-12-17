"""Read complete native test activity logs without counting omissions as passes."""
from collections import Counter
from pathlib import Path
import argparse
import re
import xml.etree.ElementTree as xml


def results(text):
    if "#endTestsCasesTime" not in text.splitlines():
        raise ValueError("Missing dEQP completion marker")
    cases = {}
    for block in text.split("#beginTestCaseResult ")[1:]:
        path, data = block.split("\n", 1)
        body, end, _ = data.partition("#endTestCaseResult")
        if not end or path in cases:
            raise ValueError(f"Duplicate or incomplete case {path}")
        root = xml.fromstring(body.strip())
        status = root.find("Result")
        if root.attrib.get("CasePath") != path or status is None:
            raise ValueError(f"Malformed result for {path}")
        cases[path] = status.attrib["StatusCode"]
    if not cases:
        raise ValueError("No test cases in requested group")
    return cases


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("log", type=Path)
    parser.add_argument("--focus", action="store_true", help="require all names in focus.txt")
    args = parser.parse_args()
    text = args.log.read_text()
    cases = results(text)
    for key in ("deviceName", "apiVersion", "driverVersion"):
        field = re.search(rf"\b{key}: ([^\n<]+)", text)
        if field:
            print(key, field.group(1))
    print("Results", len(cases), *[f"{k}={n}" for k, n in sorted(Counter(cases.values()).items())])
    for path, status in cases.items():
        if status not in ("Pass", "NotSupported"):
            print(status, path)
    if args.focus:
        wanted = set(Path(__file__).with_name("focus.txt").read_text().splitlines())
        if set(cases) != wanted:
            print("Missing", sorted(wanted - cases.keys()))
            print("Unexpected", sorted(cases.keys() - wanted))
            return 2
    return int(any(code not in ("Pass", "NotSupported") for code in cases.values()))


if __name__ == "__main__":
    raise SystemExit(main())
