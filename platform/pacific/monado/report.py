#!/usr/bin/env python3
# SPDX-License-Identifier: Apache-2.0
"""Verify an untrimmed Go guest log segment containing a single Monado shader run."""
import argparse
import json
from pathlib import Path
import re


def check(log):
    rows = [line.strip().split("GoMonado ", 1)[1].strip()
            for line in log.splitlines() if "GoMonado " in line.strip()]
    if len(rows) != 8 or rows[0] != "begin" or rows[-1] != "finished pass=1":
        raise ValueError("Need a single complete GoMonado run")
    sensors = re.fullmatch(r"sensors manager=([01]) accel=([01]) gyro=([01])", rows[1])
    gpu = re.fullmatch(r"gpu=(.+) samplers=(\d+) sampled=(\d+)", rows[2])
    if not sensors or not gpu:
        raise ValueError("Missing sensor or GPU record")
    peak = 0
    for row, expected in zip(rows[3:-1], [(16, 0), (16, 1), (32, 0), (32, 1)]):
        m = re.fullmatch(r"layers=(\d+) reverse=([01]) pixels=8192 bad_left=0 bad_right=0 max_error=(\d+)", row)
        if not m or (int(m[1]), int(m[2])) != expected or int(m[3]) > 2:
            raise ValueError("Missing, reordered or incorrect eye pixels")
        peak = max(peak, int(m[3]))
    return dict(manager=bool(int(sensors[1])), accelerometer=bool(int(sensors[2])),
                gyroscope=bool(int(sensors[3])), gpu=gpu[1], samplers=int(gpu[2]),
                sampled=int(gpu[3]), pixels=4*8192, max_error=peak)


if __name__ == "__main__":
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument("log", type=Path)
    print(json.dumps(check(p.parse_args().log.read_text(errors="replace")), indent=2))
