#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""Compile a review-only built-in against the existing, trusted Pacific Kbuild tree."""
from pathlib import Path
import argparse
import hashlib
import subprocess
import sys

here = Path(__file__).resolve().parent
sys.path.insert(0, str(here.parent))
from relink import flags

p = argparse.ArgumentParser(description=__doc__)
for arg in ("out","tree","cc","dest"):
    p.add_argument(arg, type=Path)
a = p.parse_args()
out, tree, dest = a.out.resolve(), a.tree.resolve(), a.dest.resolve()
if any(dest.is_relative_to(path) for path in (out,tree)):
    raise SystemExit("use private scratch space")
tools = a.cc.absolute().parent
drivers = tree / "drivers/pinctrl"
for path,digest in (
    ("qcom/pinctrl-msm.c", "ea8ecbef2f156af96f18a80ff9ddaed87ec783db2fc242b6662fa368e1ca5b47"),
    ("pinconf.c", "c7817627ebb1af704986018bc11899b5ce90500e54bda6fb9ef4af84455dcd5f")
):
    if hashlib.sha256((drivers / path).read_bytes()).hexdigest()!=digest:
        raise SystemExit("unreviewed pinconf implementation")
dest.mkdir(mode=0o700)
obj = dest / "pacific-pa-sense.o"
opts = flags(out, "drivers/soc/qcom/qdsp6v2/.adsp-loader.o.cmd")
opts = [s.replace("pacific_avcs","pacific_pa_sense") for s in opts]
subprocess.run([tools/"clang", *opts, "-I", drivers, "-c", "-o", obj,
                here/"pacific-pa-sense.c"], cwd=out, check=True)
print(obj)
allowed = set("""
__msecs_to_jiffies __stack_chk_fail __stack_chk_guard delayed_work_timer_fn
get_pinctrl_dev_from_of_node of_device_is_compatible of_find_node_opts_by_path
of_parse_phandle of_parse_phandle_with_args of_property_read_string pin_config_group_get
pinctrl_dev_get_devname printk queue_delayed_work_on strcmp system_wq
""".split())
imports = subprocess.check_output([tools / "llvm-nm", "-u", obj],text=True)
if {line.split()[-1] for line in imports.splitlines()} != allowed:
    raise SystemExit("unreviewed imports")
symbols = {line.split()[-1] for line in (out / "System.map").read_text().splitlines() if line.strip()}
if not allowed <= symbols:
    raise SystemExit("missing kernel symbol")
print("Expected imports and kernel symbols. No pin or regulator setter.")
