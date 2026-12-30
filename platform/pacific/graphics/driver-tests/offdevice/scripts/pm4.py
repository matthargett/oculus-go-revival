# SPDX-License-Identifier: Apache-2.0
"""Summarise a command-stream dump written by the fake KGSL layer (FAKE_KGSL_DUMP=file).

  python3 -I pm4.py DUMP [--frame N] [--ops]

For one submission (default: the last) it prints the top-level buffer as a sequence of
events: draws, calls into second-level buffers, render-mode changes, bin selection and the
points where the GPU may switch to a waiting higher-priority context (CP_CONTEXT_SWITCH_YIELD).
Packet layout and opcode numbers are the public ones in the Linux kernel's adreno_pm4types.h
and Mesa's adreno_pm4.xml.
"""
import sys, collections

OPS = {0x10: 'NOP', 0x13: 'WAIT_FOR_ME', 0x1c: 'YIELD_ENABLE', 0x1d: 'SKIP_IB2_ENABLE_GLOBAL',
       0x23: 'SKIP_IB2_ENABLE_LOCAL', 0x26: 'WAIT_FOR_IDLE', 0x2c: 'BLIT', 0x2f: 'SET_BIN_DATA5',
       0x38: 'DRAW_INDX_OFFSET', 0x3f: 'INDIRECT_BUFFER', 0x43: 'SET_DRAW_STATE',
       0x44: 'COND_EXEC', 0x46: 'EVENT_WRITE', 0x48: 'ME_INIT', 0x50: 'COMPUTE_CHECKPOINT',
       0x55: 'SET_PROTECTED_MODE', 0x62: 'REG_TEST', 0x65: 'SET_MARKER', 0x69: 'PREEMPT_ENABLE_GLOBAL',
       0x6a: 'PREEMPT_ENABLE_LOCAL', 0x6b: 'CONTEXT_SWITCH_YIELD', 0x6c: 'SET_RENDER_MODE',
       0x6d: 'COMPUTE_CHECKPOINT', 0x6e: 'CONTEXT_REG_BUNCH', 0x70: 'WAIT_REG_MEM', 0x3d: 'MEM_WRITE',
       0x5c: 'CONTEXT_SWITCH', 0x3e: 'REG_TO_MEM', 0x45: 'COND_WRITE5', 0x71: 'EXEC_CS'}
MODES = {1: 'BYPASS', 2: 'BINNING', 3: 'GMEM', 5: 'BLIT2D', 7: 'BLIT2DSCALE', 8: 'END2D'}


def load(path):
    subs = collections.OrderedDict()
    for line in open(path):
        head, _, body = line.partition(':')
        f = head.split()
        if f[0] != 'IB' or 'unmapped' in body:
            continue
        key = (int(f[1]), int(f[2]))
        subs.setdefault(key, []).append((int(f[3]), int(f[4], 16), [int(w, 16) for w in body.split()]))
    return subs


def packets(words):
    i = 0
    while i < len(words):
        h = words[i]
        t = h >> 28
        if t == 7:
            n = h & 0x7fff
            yield ('op', (h >> 16) & 0x7f, words[i + 1:i + 1 + n])
        elif t == 4:
            n = h & 0x7f
            yield ('reg', (h >> 8) & 0x3ffff, words[i + 1:i + 1 + n])
        else:
            n = 0
            yield ('raw', h, [])
        i += 1 + n


def count(bufs, addr, seen=None):
    """Draws inside the buffer at addr, following calls."""
    by = {a: w for _, a, w in bufs}
    c = collections.Counter()
    def walk(a, depth):
        for kind, op, args in packets(by.get(a, [])):
            if kind != 'op':
                continue
            c[OPS.get(op, hex(op))] += 1
            if op == 0x3f and len(args) >= 3 and depth < 4:
                walk(args[0] | args[1] << 32, depth + 1)
    walk(addr, 0)
    return c


def describe(bufs, ops=False):
    top = [b for b in bufs if b[0] == 0]
    out = []
    for _, addr, words in top:
        out.append(f'top-level buffer 0x{addr:x}, {len(words)} words')
        for kind, op, args in packets(words):
            if kind != 'op':
                continue
            name = OPS.get(op, hex(op))
            if op == 0x3f and len(args) >= 3:
                c = count(bufs, args[0] | args[1] << 32)
                inner = ', '.join(f'{k} x{v}' for k, v in sorted(c.items()) if k in ('DRAW_INDX_OFFSET', 'CONTEXT_SWITCH_YIELD', 'BLIT', 'SET_BIN_DATA5', 'INDIRECT_BUFFER'))
                out.append(f'  call {args[2] & 0xfffff:5d} words  [{inner}]')
            elif op == 0x6c:
                out.append(f'  SET_RENDER_MODE {MODES.get(args[0] & 0x1ff, args[0])}')
            elif op == 0x6b:
                out.append('  ** CONTEXT_SWITCH_YIELD ' + ' '.join(f'{a:x}' for a in args))
            elif op in (0x1c, 0x69, 0x6a, 0x38, 0x2c, 0x65, 0x2f, 0x1d, 0x23) or ops:
                out.append(f'  {name} ' + ' '.join(f'{a:x}' for a in args[:4]))
    return out


if __name__ == '__main__':
    if len(sys.argv) < 2:
        sys.exit(__doc__)
    subs = load(sys.argv[1])
    keys = list(subs)
    n = int(sys.argv[sys.argv.index('--frame') + 1]) if '--frame' in sys.argv else len(keys) - 1
    print(f'{len(keys)} submissions; showing {keys[n]} (context, timestamp)')
    total = collections.Counter()
    for _, a, _w in [b for b in subs[keys[n]] if b[0] == 0]:
        total += count(subs[keys[n]], a)
    print('totals:', ', '.join(f'{k} x{v}' for k, v in sorted(total.items())))
    print('\n'.join(describe(subs[keys[n]], '--ops' in sys.argv)))
