"""Apply a candidate patch to temporary copies and compile selected callbacks with host doubles."""
import argparse
import os
from pathlib import Path
import re
import shutil
import subprocess
import tempfile

HERE = Path(__file__).resolve().parent


def function(text, name):
    start = text.index("static int " + name + "(")
    return text[start:text.index("\n}", start) + 2]


def check(source, target):
    patch = HERE / (target + "-uinput.patch")
    with tempfile.TemporaryDirectory() as tmp:
        root = Path(tmp)
        for name in re.findall(r"^--- a/(.*)$", patch.read_text(), re.M):
            dest = root / name
            dest.parent.mkdir(parents=True, exist_ok=True)
            shutil.copyfile(source / name, dest)
        subprocess.run(["patch", "-f", "-F", "0", "-p1", "-i", str(patch)], cwd=root, check=True)
        driver = (root / "drivers/input/misc/uinput.c").read_text()
        assert "dev->flush = uinput_dev_flush;" in driver
        assert "uinput_request_done" not in driver
        assert driver.count("init_completion(&request->done);") == 1
        if target == "pacific":
            core = (root / "drivers/input/ff-core.c").read_text()
            assert "EXPORT_SYMBOL_GPL(input_ff_flush)" in core
            assert "dev->flush = input_ff_flush;" in core
            assert "int input_ff_flush(" in (root / "include/linux/input.h").read_text()
        c = (HERE / "test_uinput.c").read_text()
        callbacks = "\n".join(function(driver, name) for name in ("uinput_dev_flush", "uinput_request_submit"))
        unit = root / "test.c"
        unit.write_text(c.replace("/* CALLBACKS */", callbacks))
        binary = root / "check"
        subprocess.run([os.environ.get("CC", "cc"), "-std=c11", "-Wall", "-Wextra", "-Werror",
                        str(unit), "-o", str(binary)], check=True)
        subprocess.run([str(binary)], check=True)
    print(target, "callback checks passed")


if __name__ == "__main__":
    cli = argparse.ArgumentParser(description=__doc__)
    cli.add_argument("target", choices=["pacific", "marlin"])
    cli.add_argument("source", type=Path)
    args = cli.parse_args()
    check(args.source, args.target)
