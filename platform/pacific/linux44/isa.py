#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""Count static A5xx private, shared and varying sites in captured shaders.

Read one private mapping directory. Output excludes addresses and binaries.
The source of the opcode layout is Mesa src/freedreno/isa/ir3-cat{0,2,3,6}.xml.
This is an offline diagnostic for Prism on the Go. No register access.
"""
from collections import Counter, defaultdict
from hashlib import sha256
import json
from pathlib import Path
import struct
import sys

from tile_packets import readfiles, ranges, u64

OPS = {1: 'ldl', 2: 'ldp', 4: 'stl', 5: 'stp', 10: 'ldlw', 11: 'stlw', 31: 'ldlv'}
TYPES = ('f16', 'f32', 'u16', 'u32', 's16', 's32', 'u8', 's8')
FIELDS = ('full', 'half', 'pvt_per_item', 'pvt_total')


def sext13(value):
    return (value ^ 4096) - 4096


def mem(x):
    """Decode selected category-6 instructions, failing on unexpected forms."""
    if x >> 61 != 6:
        return None
    op = (x >> 54) & 31
    if op not in OPS:
        return None
    size = (x >> 24) & 255
    if not size:
        raise ValueError('empty cat6 payload')
    if op == 31:
        if x & 1 or (x >> 14) & 0x3ff != 0x300:
            raise ValueError('unsupported ldlv')
        base = None
        off = (x >> 1) & 8191
    elif op in (1, 2, 10):
        if not (x & 1 and (x >> 23) & 1):
            raise ValueError('unsupported load')
        base = (x >> 14) & 255
        off = sext13((x >> 1) & 8191)
    else:
        if not ((x >> 23) & 1 and (x >> 40) & 1) or (op == 5 and x & 1):
            raise ValueError('unsupported store')
        base = (x >> 41) & 255
        off = sext13(((x >> 9) & 31) << 8 | ((x >> 32) & 255))
    return OPS[op], TYPES[(x >> 49) & 7], base, off, size


def opcode_slots(words):
    """Encoded A5xx slots. Count each once, without expanding repeat bits."""
    counts = {'cmps.f': 0, 'cmps.f_same_src_cond5': 0, 'sel.b32': 0, 'mad.f32': 0}
    for x in words:
        if x >> 61 == 2 and ((x >> 53) & 63) == 5:
            counts['cmps.f'] += 1  # both half and full inputs
            # Include all register modifiers in each 16-bit source.
            # Without REPEAT the two R bits can be a NOP delay. With
            # REPEAT they must agree to keep operands equal throughout.
            same = (x & 0xffff) == ((x >> 16) & 0xffff)
            repeat = (x >> 40) & 3
            same_step = ((x >> 43) & 1) == ((x >> 51) & 1)
            if same and ((x >> 48) & 7) == 5 and (not repeat or same_step):
                counts['cmps.f_same_src_cond5'] += 1
        elif x >> 61 == 3 and not ((x >> 13) & 1):
            op = (x >> 55) & 15
            if op == 9:
                counts['sel.b32'] += 1
            elif op == 7:
                counts['mad.f32'] += 1
    return counts


def alu(words):
    """Selected full-input A5xx FP arithmetic, including repeat modifiers."""
    counts = {'add.f': 0, 'mul.f': 0, 'floor.f': 0, 'mad.f32': 0}
    binary = {0: 'add.f', 3: 'mul.f', 9: 'floor.f'}
    for x in words:
        key = None
        if x >> 61 == 2 and (x >> 52) & 1:
            key = binary.get((x >> 53) & 63)
        elif x >> 61 == 3 and ((x >> 55) & 15) == 7 and not (x >> 13) & 1:
            key = 'mad.f32'
        if key:
            counts[key] += 1 + ((x >> 40) & 3)
    return counts


def end(x):
    # Category 0, zero immediate, opcode 6. Ignore optional sync flags.
    return (x >> 61 == 0 and (x >> 55) & 15 == 6 and
            ((x >> 49) & 1) == 0 and ((x >> 52) & 7) == 0 and
            ((x >> 45) & 7) == 0 and ((x >> 35) & 31) == 0 and
            (x & 0xffffffff) == 0)


def program(data):
    """One terminal END followed by zeros to a 16-slot group boundary.

    Input is bounded by a mapping end or the next shader. Constant data can
    follow the final group. Reject ambiguous or truncated programs.
    """
    if not data or len(data) % 8 or len(data) > 2 << 20:
        raise ValueError('invalid A5xx image extent')
    words = struct.unpack('<%dQ' % (len(data) // 8), data)
    ends = [i + 1 for i, x in enumerate(words) if end(x)]
    if len(ends) != 1:
        raise ValueError('missing or ambiguous END')
    slots = ends[0]
    padded = (slots + 15) & ~15
    if padded > len(words) or any(words[slots:padded]):
        raise ValueError('invalid or truncated instruction padding')
    counts = Counter(dict.fromkeys(OPS.values(), 0))
    sites = []
    for pc, x in enumerate(words[:slots]):
        hit = mem(x)
        if hit:
            counts[hit[0]] += 1
            sites.append((pc,) + hit)
    return dict(slots=slots, groups=padded // 16, sites=sites, counts=dict(counts),
                opcode_slots=opcode_slots(words[:slots]),
                arithmetic=alu(words[:slots]), sha256=sha256(data[:slots * 8]).hexdigest())


def shader_packets(files):
    """Extract app shader writes from valid A5xx command packet runs."""
    for words in files.values():
        for _, _, packets in ranges(words):
            state = {}
            for i, kind, key, n in packets:
                data = words[i + 1:i + 1 + n]
                if kind == 4:
                    changes = dict(enumerate(data, key))
                elif key == 0x5c and n % 2 == 0:
                    changes = dict(zip(data[::2], data[1::2]))
                else:
                    # CP_LOAD_STATE4, indirect constants, vertex or fragment.
                    if (key == 0x30 and n == 3 and data[0] >> 16 & 3 == 2
                            and data[1] & 3 == 1 and data[0] >> 18 & 15 in (8, 12)):
                        stage = 'vs' if data[0] >> 18 & 15 == 8 else 'fs'
                        if stage in state:
                            state[stage]['constants'].add(u64(data[1] & ~3, data[2]))
                    continue
                for stage, ctrl, obj, length in (
                        ('vs', 0xe590, 0xe5ac, 0xe7c4),
                        ('fs', 0xe5c0, 0xe5c3, 0xe7d8)):
                    if not changes.keys() & {ctrl, obj, obj+1, obj+2, obj+3, obj+4, obj+5, length}:
                        continue
                    record = state.setdefault(stage, dict(stage=stage, constants=set()))
                    # A new control block can precede OBJ_START or follow it.
                    if record.get('addr') and ((ctrl in changes and 'full' in record) or
                                               obj in changes or length in changes):
                        yield record
                        record = state[stage] = dict(stage=stage, constants=set())
                    if ctrl in changes:
                        v = changes[ctrl]
                        record.update(full=(v >> 10) & 63, half=(v >> 4) & 63)
                    if obj in changes or obj+1 in changes:
                        if obj not in changes or obj+1 not in changes:
                            raise ValueError('split shader address')
                        record['addr'] = u64(changes[obj], changes[obj+1])
                    if obj+2 in changes:
                        record['pvt_per_item'] = (changes[obj+2] & 255) << 9
                    # SP_{VS,FS}_PVT_MEM_ADDR. Only use a complete write
                    # of both address words alongside both size fields.
                    if any(obj+i in changes for i in range(2, 6)):
                        record.pop('pvt_base', None)
                    if all(obj+i in changes for i in range(2, 6)):
                        record['pvt_base'] = u64(changes[obj+3], changes[obj+4])
                    if obj+5 in changes:
                        record['pvt_total'] = (changes[obj+5] & 0x3ffff) << 12
            for r in state.values():
                if r.get('addr'):
                    yield r


def correlate(images, records):
    """Pair per-stage packets with code in the same address space."""
    profiles = defaultdict(set)
    constants = defaultdict(set)
    bases = defaultdict(set)
    for r in records:
        key = (r['stage'], r['addr'])
        bases[key].add(r.get('pvt_base'))
        profiles[key].add(tuple(r.get(k) for k in FIELDS))
        constants[key].update(r.get('constants', []))
    if not profiles:
        raise ValueError('no shader objects found')
    # Observed OBJ_START values have tag bits below the 128-byte
    # program alignment. Accept only tags seen in these Prism snapshots.
    starts = sorted({a & ~7 for stage, a in profiles})
    bounds = dict(zip(starts, starts[1:]))
    rows = []
    for (stage, raw), values in profiles.items():
        a = raw & ~7
        row = dict(stage=stage)
        rows.append(row)
        try:
            if not a or a % 128 or (raw & 7) not in (0, 1, 3):
                raise ValueError('unexpected shader address format')
            candidates = [b[a - lo:min(bounds.get(a, lo + len(b)) - lo, len(b))]
                          for lo, b in images if lo <= a < lo + len(b)]
            if len(candidates) != 1:
                raise ValueError('no unique shader mapping')
            data = candidates[0]
            starts_here = [v for v in constants[stage, raw] if a < v < a + len(data)]
            if starts_here:
                data = data[:min(starts_here) - a]
            row.update(program(data))
            row['constants_boundary'] = bool(starts_here)
            if starts_here and row['groups'] * 128 != len(data):
                raise ValueError('constants boundary disagrees with END')
            if not starts_here and any(data[row['groups'] * 128:]):
                raise ValueError('unbounded data after END')
            if len(values) != 1:
                raise ValueError('ambiguous control/private fields')
            row.update(zip(FIELDS, next(iter(values))))
            if row['full'] is None or row['half'] is None:
                raise ValueError('missing control fields')
            # GLES may omit both private registers entirely. Report null
            # without discarding an independently validated shader body.
            if (row['pvt_per_item'] is None) != (row['pvt_total'] is None):
                raise ValueError('partial private memory fields')
        except ValueError as error:
            row['reason'] = str(error)
    # Compare inside one address space, only after validating both
    # programs. Do not report any addresses or infer simultaneous use.
    active = {}
    for key, row in zip(profiles, rows):
        if ('reason' not in row and row['pvt_per_item'] and row['pvt_total']
                and len(bases[key]) == 1 and all(bases[key])):
            active[key] = next(iter(bases[key]))
    for key, row in zip(profiles, rows):
        peers = {b for (stage, _), b in active.items() if stage != key[0]}
        row['pvt_same_base_other_stage'] = (
            active[key] in peers if key in active and peers else None)
        if key in active:
            lengths = [len(b) for lo, b in images if lo == active[key]]
            if len(lengths) == 1:
                row['pvt_mapping_bytes'] = lengths[0]
    return sorted(rows, key=lambda r: (r['stage'], r.get('slots', 0), r.get('sha256', '')))


def inspect(files):
    images = []
    for addr, words in files.items():
        if sys.byteorder != 'little':
            words = words[:]
            words.byteswap()
        images.append((addr, words.tobytes()))
    return correlate(images, shader_packets(files))


if __name__ == '__main__':
    if len(sys.argv) != 2:
        sys.exit('usage: isa.py MAPPING_DIR')
    rows = inspect(readfiles(Path(sys.argv[1])))
    print(json.dumps(rows, indent=2))
    sys.exit(1 if any('reason' in row for row in rows) else 0)
