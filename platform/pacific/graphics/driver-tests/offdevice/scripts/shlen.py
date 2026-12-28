# SPDX-License-Identifier: Apache-2.0
"""Measure the programs in a FAKE_KGSL_DUMP file (the "SH" lines).

An a5xx instruction is 64 bits; its category is the top three bits. Category 0 holds flow
control: opcode (bits 55..58) 0 is nop, 1 branch, 2 jump, 3 call, 4 return, 5 kill, 6 end.
The program is counted up to its first "end": the driver stores other programs after it in
the same allocation, and the dump runs to the end of that.

  python3 -I shlen.py DUMP...
"""
import sys

CAT = ['flow', 'move', 'arith', 'math', 'cat4', 'texture', 'memory', 'cat7']


def programs(path):
    seen = {}
    for line in open(path):
        if not line.startswith('SH ') or 'unmapped' in line:
            continue
        head, data = line.split(':')
        reg = int(head.split()[3])
        words = [int(x, 16) for x in data.split()]
        seen[reg] = [(words[i + 1] << 32) | words[i] for i in range(0, len(words) - 1, 2)]
    return seen


def measure(ins):
    used = max((i for i, x in enumerate(ins) if x), default=-1) + 1
    ins = ins[:used]
    ends = [i for i, x in enumerate(ins) if x >> 61 == 0 and (x >> 55) & 0xf == 6]
    body = ins[:ends[0] + 1] if ends else ins
    cats = [0] * 8
    flow = [0] * 16
    for x in body:
        cats[x >> 61] += 1
        if x >> 61 == 0:
            flow[(x >> 55) & 0xf] += 1
    return len(body), cats, flow


if __name__ == '__main__':
    for path in sys.argv[1:]:
        for reg, ins in sorted(programs(path).items()):
            n, cats, flow = measure(ins)
            stage = {0xe5ac: 'vertex', 0xe5c3: 'fragment'}.get(reg, hex(reg))
            print(f'{path} {stage}: {n} instructions; ' + ' '.join(f'{k}={v}' for k, v in zip(CAT, cats) if v)
                  + f'; nop={flow[0]} branch={flow[1]} jump={flow[2]} call={flow[3]} ret={flow[4]} kill={flow[5]} end={flow[6]}')
