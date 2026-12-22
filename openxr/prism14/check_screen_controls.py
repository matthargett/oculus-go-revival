#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""Run negative controls entirely in memory against the guest's raw RGB data."""
from pathlib import Path
import sys
from verify_screen import screen, W, H


def controls(path):
    raw = path.read_bytes()
    screen(raw)
    rows = [raw[16 + y * 8 * W:16 + (y + 1) * 8 * W] for y in range(H)]
    left, right = [r[:4*W] for r in rows], [r[4*W:] for r in rows]
    for mode, a, b in [('duplicated', left, left), ('swapped', right, left)]:
        try:
            screen(raw[:16] + b''.join(x+y for x, y in zip(a,b)))
        except ValueError as e:
            if ('duplicated eye' if mode == 'duplicated' else 'reversed disparity') not in str(e):
                raise
            print(path.name, mode, 'rejected', e)
        else:
            raise AssertionError(mode + ' unexpectedly passed')


if __name__=='__main__':
    if len(sys.argv) < 2:
        raise SystemExit('usage: check_screen_controls.py SCREEN.raw ...')
    for p in sys.argv[1:]:
        controls(Path(p))
