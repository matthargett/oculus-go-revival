#!/usr/bin/env python3
# SPDX-License-Identifier: Apache-2.0
"""Validate only the pinned Android 14 provoking-vertex group on the Go."""
from pathlib import Path
import re
import sys
from collections import Counter

ROOT = 'dEQP-VK.rasterization.provoking_vertex.'
MODES = ('default', 'first', 'last', 'per_pipeline')
TYPES = ('line_list', 'line_strip', 'triangle_list', 'triangle_strip', 'triangle_fan')


def expected():
    for kind in ('draw', 'transform_feedback'):
        for mode in MODES:
            if kind != 'draw' and mode == 'default':
                continue
            for primitive in TYPES + tuple(t+'_with_adjacency' for t in TYPES[:-1]):
                name = '.'.join((kind, mode, primitive))
                yield name, ('Pass' if kind == 'draw' and primitive in TYPES else 'NotSupported')


def parse(text):
    rows = {}
    current = result = None
    done = False
    for line in text.splitlines():
        if line.startswith('#beginTestCaseResult '):
            name = line.split()[1]
            if done or current or not name.startswith(ROOT):
                raise ValueError('unexpected or nested case')
            current = name[len(ROOT):]
            if current in rows:
                raise ValueError('duplicate case')
        match = re.search(r'<Result StatusCode="([^"]+)"', line)
        if match:
            if result or not current:
                raise ValueError('orphaned or duplicate result')
            result = match[1]
        if line.startswith('#endTestCaseResult'):
            if not current or not result:
                raise ValueError('incomplete case')
            rows[current] = result
            current = result = None
        if line == 'END_QPA' or line.startswith('#endTestsCasesTime'):
            done = True
    if not done or current or set(rows) != set(dict(expected())):
        raise ValueError('missing end marker or incomplete group')
    return rows


def main():
    rows = parse(Path(sys.argv[1]).read_text(errors='replace'))
    print(dict(Counter(rows.values())))
    bad = [k for k, v in expected() if rows[k] != v]
    for k in bad:
        print(k, rows[k])
    return int(bool(bad))


if __name__ == '__main__':
    sys.exit(main())
