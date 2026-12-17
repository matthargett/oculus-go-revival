"""Use the upstream packed USB and BT records as independent fixtures for the Go bridge."""
import argparse
import os
from pathlib import Path
import re
import subprocess
import tempfile

HERE = Path(__file__).resolve().parent
SOURCE = HERE / "test_sony.c"


def declarations(path):
    source = path.read_text()
    structures = re.findall(
        r"^struct dual(?:sense|shock4)_(?:input_report|output_report|touch_point|touch_report)"
        r"\w* \{[^}]*^\} __packed;", source, re.M | re.S)
    if len(structures) != 13:
        raise ValueError("expected the Linux v6.6 report structures")
    return "\n".join(structures)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("driver", type=Path, help="trusted v6.6 drivers/hid/hid-playstation.c")
    parser.add_argument("bridge", type=Path, help="repository input directory")
    parser.add_argument("--cross", help="also check target layouts with this NDK clang wrapper")
    args = parser.parse_args()
    with tempfile.TemporaryDirectory() as tmp:
        path = Path(tmp) / "check.c"
        path.write_text(SOURCE.read_text().replace("/* RECORDS */", declarations(args.driver)))
        options = ["-std=gnu11", "-Wall", "-Wextra", "-Werror", "-I", str(args.bridge),
                   str(path), str(args.bridge / "pad.c"), str(args.bridge / "gamepad.c")]
        if args.cross:
            subprocess.run([args.cross, *options, "-fsyntax-only"], check=True)
        exe = Path(tmp) / "check"
        subprocess.run([os.environ.get("CC", "cc"), *options, "-lm", "-lz", "-o", str(exe)], check=True)
        subprocess.run([str(exe)], check=True)
    print("Linux v6.6 Sony report fixture checks passed")
