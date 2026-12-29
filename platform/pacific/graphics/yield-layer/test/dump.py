# SPDX-License-Identifier: Apache-2.0
"""Read command-stream dumps of the off-device rig (FAKE_KGSL_DUMP=file) for the yield layer tests.

  python3 -I dump.py seq DUMP [SUBMISSION]        draws and waits of one submission, in the order the GPU runs them
  python3 -I dump.py waits DUMP [SUBMISSION]      per buffer of draws the GPU runs: draws=N waits_after=[draws followed by a wait]
  python3 -I dump.py scissors DUMP [SUBMISSION]   the scissor rectangle the GPU holds at each draw, in the order it runs them
  python3 -I dump.py same DUMP_A DUMP_B COUNT     compare the first COUNT submissions word for word
                                                  (GPU addresses may all be moved by one number of pages, see below)
  python3 -I dump.py words DUMP [FIRST [COUNT]]   command words and buffers of COUNT submissions from FIRST on
                                                  (default: all from submission 1; 0 is the test's set-up)

A "wait" is CP_WAIT_FOR_IDLE followed by CP_REG_TO_MEM inside a buffer that holds draws: what the
driver writes for vkCmdWriteTimestamp in a render pass. The driver may run a pass's draws more than
once (once per view under multiview; a binning run and one run per bin when it tiles), so "waits"
prints one entry per run, joined by " | ", marked "binning" when the run is the binning pass and
"yield" when the driver wrote its own CP_CONTEXT_SWITCH_YIELD before it. SUBMISSION counts from 0
(default 2, the second frame of gpuchunk and yieldtest). "scissors" follows the register writes
to GRAS_SC_SCREEN_SCISSOR_TL/BR (0xe0aa, 0xe0ab), also through the state groups of
CP_SET_DRAW_STATE, and prints "x,y WxH" per draw, the draws of one run joined by "; " and the
runs by " | ". Packet layout as in ../../driver-tests/offdevice/scripts/pm4.py.

"same": on the rig a GPU address is an address in the test process, so two runs whose processes
mapped one page more or less before the driver's first allocation give the same commands at
addresses that all differ by that much (seen with the wrapper module, depending on the length of
the output directory's path). Such a pair counts as the same, and the line printed says so. The
rule is strict: the same lines and fields, and every field that differs is an address inside the
range the dump's own buffers span, moved by the same whole number of pages.
"""
import collections
import sys

OPS = {0x13: 'WAIT_FOR_ME', 0x26: 'WAIT_FOR_IDLE', 0x38: 'DRAW', 0x3e: 'REG_TO_MEM', 0x6b: 'YIELD', 0x6c: 'SET_RENDER_MODE'}
MODES = {1: 'BYPASS', 2: 'BINNING', 3: 'GMEM'}


def load(path):
    subs = collections.OrderedDict()
    for line in open(path):
        head, _, body = line.partition(':')
        f = head.split()
        if f[0] != 'IB' or 'unmapped' in body:
            continue
        subs.setdefault((int(f[1]), int(f[2])), []).append((int(f[3]), int(f[4], 16), [int(w, 16) for w in body.split()]))
    return subs


def packets(words):
    i = 0
    while i < len(words):
        h = words[i]
        t = h >> 28
        n = h & 0x7fff if t == 7 else h & 0x7f if t == 4 else 0
        if t == 7:
            yield (h >> 16) & 0x7f, words[i + 1:i + 1 + n]
        i += 1 + n


def flat(bufs):
    """[(depth, name, words-of-a-called-buffer)] in execution order, following calls."""
    by = {a: w for _, a, w in bufs}
    out = []

    def walk(addr, depth):
        for op, args in packets(by.get(addr, [])):
            if op == 0x3f and len(args) >= 3:
                out.append((depth, 'CALL', args[2] & 0xfffff))
                if depth < 4:
                    walk(args[0] | args[1] << 32, depth + 1)
                out.append((depth, 'RETURN', 0))
            elif op in OPS:
                out.append((depth, OPS[op], args[0] & 0x1ff if op == 0x6c and args else 0))
    for depth, addr, _ in bufs:
        if depth == 0:
            walk(addr, 0)
    return out


def scissors(bufs):
    """One list per top-level buffer that holds draws: the scissor register pair in force at each CP_DRAW."""
    by = {a: w for _, a, w in bufs}
    reg = {}
    runs = []

    def walk(addr, depth, out):
        words = by.get(addr, [])
        i = 0
        while i < len(words):
            h = words[i]
            t = h >> 28
            n = h & 0x7fff if t == 7 else h & 0x7f if t == 4 else 0
            args = words[i + 1:i + 1 + n]
            i += 1 + n
            if t == 4:
                first = (h >> 8) & 0x3ffff
                for k, v in enumerate(args):
                    reg[first + k] = v
            elif t == 7:
                op = (h >> 16) & 0x7f
                if op == 0x3f and len(args) >= 3 and depth < 4:           # CP_INDIRECT_BUFFER
                    walk(args[0] | args[1] << 32, depth + 1, out)
                elif op == 0x43:                                          # CP_SET_DRAW_STATE: (flags, address) groups
                    for j in range(0, len(args) - 2, 3):
                        a = args[j + 1] | args[j + 2] << 32
                        if a in by and depth < 6:
                            walk(a, depth + 1, out)
                elif op == 0x38:                                          # CP_DRAW_INDX_OFFSET
                    tl, br = reg.get(0xe0aa, 0), reg.get(0xe0ab, 0)
                    x0, y0, x1, y1 = tl & 0x7fff, tl >> 16 & 0x7fff, br & 0x7fff, br >> 16 & 0x7fff
                    out.append(f'{x0},{y0} {x1 - x0 + 1}x{y1 - y0 + 1}')
    for depth, addr, _ in bufs:
        if depth == 0:
            out = []
            walk(addr, 0, out)
            if out:
                runs.append(out)
    return runs


def waits(events):
    """One entry per top-level call that holds draws: (binning?, yield before?, draws, [n: a wait follows draw n and a draw follows the wait])."""
    runs, mode, yielded, cur, depth0, prev, pending = [], 0, False, None, 0, None, None
    for depth, name, arg in events:
        if name == 'CALL':
            if depth == 0:
                cur, pending = [0, []], None
        elif name == 'RETURN':
            if depth == 0 and cur is not None:
                if cur[0]:
                    runs.append((mode == 2, yielded, cur[0], cur[1]))
                    yielded = False
                cur = None
        elif name == 'SET_RENDER_MODE' and depth == 0:
            mode = arg
        elif name == 'YIELD':
            yielded, mode = True, 0      # the bins follow the binning run with no render-mode packet of their own
        elif cur is not None and name == 'DRAW':
            if pending is not None:
                cur[1].append(pending)
            pending = None
            cur[0] += 1
        elif cur is not None and name == 'REG_TO_MEM' and prev == 'WAIT_FOR_IDLE' and cur[0]:
            pending = cur[0]
        prev = name
    return runs


def first_lines(path, count):
    out, seen = [], []
    for line in open(path):
        f = line.split(None, 3)
        if f[0] not in ('IB', 'ST', 'SH'):
            continue
        key = (f[1], f[2])
        if key not in seen:
            if len(seen) == count:
                break
            seen.append(key)
        out.append(line)
    return out, len(seen)


def moved(a, b):
    """None unless b is a with every GPU address moved by one multiple of 4096; else (that distance, the number of fields)."""
    if len(a) != len(b):
        return None
    spans = []
    for lines in (a, b):
        at = [int(x.split()[4], 16) for x in lines if x.startswith('IB')]
        if not at:
            return None
        spans.append((min(at) - (16 << 20), max(at) + (16 << 20)))
    high = spans[0][0] >> 32 << 32                # addresses are written whole or as their low 32 bits
    delta, count = None, 0
    for x, y in zip(a, b):
        xs, ys = x.split(), y.split()
        if len(xs) != len(ys):
            return None
        for u, v in zip(xs, ys):
            if u == v:
                continue
            try:
                p, q = int(u.rstrip(':'), 16), int(v.rstrip(':'), 16)
            except ValueError:
                return None
            p, q = (p if p >> 32 else p | high), (q if q >> 32 else q | high)
            if not (spans[0][0] <= p <= spans[0][1] and spans[1][0] <= q <= spans[1][1]):
                return None
            if delta is None:
                delta = q - p
            if q - p != delta or delta % 4096:
                return None
            count += 1
    return delta, count


def main(argv):
    if len(argv) < 3:
        sys.exit(__doc__)
    if argv[1] == 'same':
        count = int(argv[4])
        a, na = first_lines(argv[2], count)
        b, nb = first_lines(argv[3], count)
        words = sum(len(x.split()) - 6 for x in a if x.startswith('IB'))
        shift = moved(a, b) if a != b and na == nb == count else None
        if shift:
            print(f'submissions {na} and {nb}, dump lines {len(a)} and {len(b)}, command words {words}, identical=True '
                  f'once the {shift[1]} GPU addresses are moved by {shift[0] // 4096} page(s)')
            return 0
        print(f'submissions {na} and {nb}, dump lines {len(a)} and {len(b)}, command words {words}, identical={a == b and na == count}')
        if a != b:
            for i, (x, y) in enumerate(zip(a, b)):
                if x != y:
                    xs, ys = x.split(), y.split()
                    diff = [k for k in range(min(len(xs), len(ys))) if xs[k] != ys[k]]
                    print(f'first difference: line {i} ({" ".join(xs[:5])} | {" ".join(ys[:5])}), {len(xs)} and {len(ys)} fields, differing fields {diff[:8]}')
                    break
        return 0 if a == b and na == count else 1
    subs = load(argv[2])
    keys = list(subs)
    if argv[1] == 'words':
        first = int(argv[3]) if len(argv) > 3 else 1
        chosen = keys[first:first + int(argv[4])] if len(argv) > 4 else keys[first:]
        words = [sum(len(w) for _, _, w in subs[k]) for k in chosen]
        bufs = [len(subs[k]) for k in chosen]
        each = str(words[0]) if len(set(words)) == 1 else f'{min(words)}..{max(words)}' if words else '-'
        print(f'submissions={len(chosen)} words={sum(words)} buffers={sum(bufs)} words_per_submission={each}')
        return 0
    n = int(argv[3]) if len(argv) > 3 else 2
    if argv[1] == 'scissors':
        print(' | '.join('; '.join(run) for run in scissors(subs[keys[n]])))
        return 0
    events = flat(subs[keys[n]])
    if argv[1] == 'waits':
        print(' | '.join(('binning ' if b else '') + ('yield ' if y else '') + f'draws={d} waits_after=[{",".join(map(str, a))}]' for b, y, d, a in waits(events)))
        return 0
    for depth, name, arg in events:
        if name == 'RETURN':
            continue
        print('  ' * depth + name + (f' {arg} words' if name == 'CALL' else f' {MODES.get(arg, arg)}' if name == 'SET_RENDER_MODE' else ''))
    return 0


if __name__ == '__main__':
    sys.exit(main(sys.argv))
