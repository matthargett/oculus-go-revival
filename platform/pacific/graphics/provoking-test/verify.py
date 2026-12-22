#!/usr/bin/env python3
# SPDX-License-Identifier: Apache-2.0
"""Check dedicated sample logcat and optional Android 14 CTS group output."""
import argparse
import re
from pathlib import Path


def require(condition, message):
    if not condition:
        raise SystemExit(message)


def verify_sample(path):
    text = path.read_text()
    require('LAST refused' not in text, 'HAL rejected at least one LAST pipeline')
    rows = re.findall(r'PacificPVTest (.*)', text)
    require(len(rows) == 11, f'expected 11 sample records, got {len(rows)}')
    rows = [row.strip() for row in rows]
    require(re.fullmatch(r'reported=[1-9]\d* matched=1', rows[0]), rows[0])
    for alias in range(2):
        expected = f'khr={alias} gpu=Adreno (TM) 530 last=1 perPipeline=1 xfb=0 fanXfb=0'
        require(rows[1+alias] == expected, rows[1+alias])
    for n in range(6):
        expected = (f'entry={n//2} strip={n%2} mismatches default/first/last '
                    'direct=0/0/0 indexed=0/0/0 total=0/24576')
        require(rows[3+n] == expected, rows[3+n])
    require(rows[-2:] == ['passed=6/6', 'result=PASS'], 'missing final success')
    writes = re.findall(r'PacificProvoking LAST streams=(\d+) pc=([0-9a-f]+),([0-9a-f]+)', text)
    require(len(writes) == 6, f'expected 6 state changes, got {len(writes)}')
    for count, primary, secondary in writes:
        require(int(primary, 16) & 0x400, 'missing LAST bit in primary stream')
        if count == '2':
            require(int(secondary, 16) & 0x400, 'missing LAST bit in second stream')
        else:
            require(count == '1' and secondary == '0', 'bad stream count')
    print('6/6 creation and draw variants, 144 draws, 147456 pixels correct')


def verify_cts(path):
    text = path.read_text()
    require(text.count('BEGIN_QPA') == 1 and text.count('END_QPA') == 1, 'missing CTS report')
    records = re.findall(r'^#beginTestCaseResult (\S+)(.*?)^#endTestCaseResult', text, re.M | re.S)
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
    for case, block in records:
        require(case in expected, f'unexpected or duplicate case {case}')
        status = re.findall(r'<Result StatusCode="(\w+)"', block)
        require(status == [expected.pop(case)], f'{case} returned {status}')
    require(not expected, f'{len(expected)} missing CTS cases')
    print('63/63 CTS results checked, 20 supported draws passed, 43 unsupported')


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('sample', type=Path)
    parser.add_argument('cts', nargs='?', type=Path)
    args = parser.parse_args()
    verify_sample(args.sample)
    if args.cts:
        verify_cts(args.cts)
