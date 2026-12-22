#!/usr/bin/env python3
# SPDX-License-Identifier: Apache-2.0
"""Check dedicated sample logcat and optional Android 14 CTS group output."""
import argparse
import re
from pathlib import Path


def require(condition, message):
    if not condition:
        raise SystemExit(message)


def verify_sample(path, lines=False):
    text = path.read_text()
    require('LAST refused' not in text, 'HAL rejected at least one LAST pipeline')
    tag = 'PacificLineTest' if lines else 'PacificPVTest'
    rows = [r.strip() for r in re.findall(tag + r' (.*)', text)]
    resolved = lines and any(r.startswith('samples=') for r in rows)
    groups = [(1, 224, 0), (2, 256, 64), (4, 368, 272)] if resolved else [(1, 224, 0)]
    for samples, lit, partial in groups:
        require(rows and re.fullmatch(r'reported=[1-9]\d* matched=1', rows[0]), 'missing extension')
        rows.pop(0)
        expected = []
        for alias in range(2):
            expected.append(f'khr={alias} gpu=Adreno (TM) 530 last=1 perPipeline=1 xfb=0 fanXfb=0')
            if lines:
                expected.append('bresenham=1 bits=4 strict=1 wide=0')
        for n in range(6):
            if resolved:
                expected.append(f'samples={samples} partial={partial}/0/0')
            if lines:
                expected.append(f'lit default={lit} first=192 last=192')
            expected.append(f'entry={n//2} strip={n%2} mismatches default/first/last '
                            'direct=0/0/0 indexed=0/0/0 total=0/24576')
        expected.append('passed=6/6')
        for record in expected:
            require(rows and rows[0] == record, f'expected {record!r}, got {rows[:1]}')
            rows.pop(0)
    require(rows == ['result=PASS'], 'unexpected records or missing final success')
    if lines:
        require('PacificLine refused' not in text, 'HAL refused line state')
        # Cap logging at ten changes, plus the first visit to each additional sample count.
        changes = re.findall(r'PacificLine streams=2 su=([0-9a-f]+) to ([0-9a-f]+) '
                             r'last=([01])(?: samples=(\d+))?', text)
        require(len(changes) == (12 if resolved else 10), 'missing line transitions')
        for n, (old, new, last, samples) in enumerate(changes):
            before, after = int(old, 16), int(new, 16)
            require((before ^ after) == 0x2000 and not (after & 0x2000), 'line state changed')
            require(int(last) == (n % 2 if n < 10 else 0), 'unexpected flat color mode')
            if resolved:
                require(samples == (['1']*10 + ['2','4'])[n], 'unexpected sample count')
    writes = re.findall(r'PacificProvoking LAST streams=(\d+) pc=([0-9a-f]+),([0-9a-f]+)', text)
    require(len(writes) == (8 if resolved else 6), 'unexpected LAST state change count')
    for count, primary, secondary in writes:
        require(int(primary, 16) & 0x400, 'missing LAST bit in primary stream')
        if count == '2':
            require(int(secondary, 16) & 0x400, 'missing LAST bit in second stream')
        else:
            require(count == '1' and secondary == '0', 'bad stream count')
    print(f'{6*len(groups)} variants, {144*len(groups)} draws, {147456*len(groups)} pixels correct')


def vertex_cases():
    expected = {}
    for typ in ['draw', 'transform_feedback']:
        for mode in ['default', 'first', 'last', 'per_pipeline']:
            if typ == 'transform_feedback' and mode == 'default':
                continue
            for topology in ['line_list', 'line_strip', 'triangle_list', 'triangle_strip', 'triangle_fan']:
                prefix = f'dEQP-VK.rasterization.provoking_vertex.{typ}.{mode}.{topology}'
                expected[prefix] = 'Pass' if typ == 'draw' else 'NotSupported'
                if topology != 'triangle_fan':
                    expected[prefix + '_with_adjacency'] = 'NotSupported'
    return expected


def line_cases():
    expected = {}
    for samples in [1, 2, 4, 8, 16, 32, 64]:
        group = '' if samples == 1 else f'_multisample_{samples}_bit'
        prefix = f'dEQP-VK.rasterization.primitives{group}.no_stipple.bresenham_'
        factors = ['', '_factor_0', '_factor_large'] if samples == 1 else ['']
        for topology in ['lines', 'line_strip']:
            for factor in factors:
                expected[prefix + topology + factor] = 'Pass' if samples <= 4 else 'NotSupported'
                expected[prefix + topology + '_wide' + factor] = 'NotSupported'
    return expected


def verify_cts(path, lines=False):
    text = path.read_text()
    require(text.count('BEGIN_QPA') == 1 and text.count('END_QPA') == 1, 'missing CTS report')
    records = re.findall(r'^#beginTestCaseResult (\S+)(.*?)^#endTestCaseResult', text, re.M | re.S)
    expected = line_cases() if lines else vertex_cases()
    supported = sum(status == "Pass" for status in expected.values())
    for case, block in records:
        require(case in expected, f'unexpected or duplicate case {case}')
        status = re.findall(r'<Result StatusCode="(\w+)"', block)
        require(status == [expected.pop(case)], f'{case} returned {status}')
    require(not expected, f'{len(expected)} missing CTS cases')
    print(f'{len(records)} CTS results checked, {supported} passed, {len(records) - supported} unsupported')


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--lines', action='store_true', help='check the A5xx line sample and line CTS group')
    parser.add_argument('sample', type=Path)
    parser.add_argument('cts', nargs='?', type=Path)
    args = parser.parse_args()
    verify_sample(args.sample, args.lines)
    if args.cts:
        verify_cts(args.cts, args.lines)
