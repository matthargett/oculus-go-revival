"""Verify the last isolated test run for each requested backend in threadtime logcat."""
import argparse
import re
from pathlib import Path

parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument('log', type=Path)
parser.add_argument('--pixel', action='store_true', help='also require the private Vulkan session')
args = parser.parse_args()
sessions = {}
by_pid = {}
for line in args.log.read_text(errors='replace').splitlines():
    m = re.search(r'\s(\d+)\s+\d+\s+[A-Z]\s+(?:GoMarlin|GoDawn)\s*:\s*(.*)', line)
    if not m:
        continue
    pid, message = m.groups()
    begin = re.fullmatch(r'Dawn begin backend (\d+)', message)
    if begin:
        sessions[begin[1]] = by_pid[pid] = []
    if pid in by_pid:
        by_pid[pid].append(message)


def verify(backend, label):
    lines = sessions.get(backend, [])
    required = [
        'Upstream native test bodies: 33 passed 0 failed',
        'PASS Go.ComputeReadback',
        'PASS Go.RenderReadback',
        'Total: 35 passed 0 failed, GPU errors 0',
        'CTS GPUWeb CTS cases=46 failedCases=0 executed=604 failedSubcases=0',
        'Dawn shutdown',
    ]
    if backend == '6':
        required.append('Private Pixel XL HAL ready, Vulkan 1.1.87')
    missing = set(required) - set(lines)
    if missing:
        raise SystemExit(f'{label} missing expected output: {sorted(missing)}')
    for line in lines:
        if re.match(r'FAIL|GPU error|CTS (FAIL|exception)|Device lost', line):
            raise SystemExit(f'{label} failure: {line}')
    if len(set(line for line in lines if line.startswith('PASS '))) != 35:
        raise SystemExit(f'{label} expected 35 distinct native pass records')
    groups = {}
    for line in lines:
        group = re.fullmatch(r'CTS (\w+)\.\w+ subcases=(\d+) failures=0', line)
        if group:
            groups[group[1]] = groups.get(group[1], 0) + int(group[2])
    expected = dict(clear=50, copy=342, write=24, verifyClear=42, verifyCopy=146)
    if groups != expected:
        raise SystemExit(f'{label} unexpected CTS counts {groups}')
    print(f'{label} passed 33 Dawn tests, 2 local checks, 46 GPUWeb cases / 604 subcases')


verify('8', 'GLES')
if args.pixel:
    verify('6', 'Pixel Vulkan')
