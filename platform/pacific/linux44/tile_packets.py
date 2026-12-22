#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""Offline A5xx PM4 tile diagnostics for the Prism post-fence guest probe.

A candidate command stream is a packet sequence in a CPU-visible mapping.
The same bytes can be reused for many frames, or left over from an earlier
frame. Never report stream occurrence counts as frame or transfer counts.
"""
import argparse
import json
import re
import sys
from array import array
from bisect import bisect_right
from collections import Counter
from pathlib import Path


def readfiles(directory):
    """Read private little-endian app allocations. Keep their names private."""
    files = {}
    for f in directory.glob('*.bin'):
        if f.is_symlink() or not f.is_file() or not re.fullmatch(r'(?:0x)?[0-9a-fA-F]{1,16}', f.stem):
            continue
        addr, sz = int(f.stem, 16), f.stat().st_size
        if addr % 4 or not sz or sz % 4 or sz > 128 * 1024**2 or addr in files:
            raise ValueError('invalid mapping')
        files[addr] = array('I', f.read_bytes())
        if sys.byteorder != 'little':
            files[addr].byteswap()
    if not files:
        raise ValueError('no app mappings')
    end = 0
    for base in sorted(files):
        if base < end:
            raise ValueError('overlapping mappings')
        end = base + 4 * len(files[base])
    return files


def u64(lo, hi):
    return lo | (hi << 32)


def reader(files):
    bases = sorted(files)

    def read(addr, count):
        i = bisect_right(bases, addr) - 1
        if i < 0 or addr % 4 or count <= 0:
            return None
        start = (addr - bases[i]) // 4
        page = files[bases[i]]
        if start + count <= len(page):
            return page[start:start + count]
        return None

    return read


def odd(value):
    return 1 ^ (bin(value).count('1') & 1)


def head(v):
    """Decode type 4 and type 7, checking both parity bits and reserved bits."""
    t = v >> 28
    if t == 4 and not v & 0x04000000:
        x, n = (v >> 8) & 0x3ffff, v & 127
        if 0 < x < 65536 and n and odd(x) == v >> 27 & 1 and odd(n) == v >> 7 & 1:
            return t, x, n
    if t == 7 and not v & 0x0f004000:
        x, n = v >> 16 & 127, v & 0x3fff
        if x and odd(x) == v >> 23 & 1 and odd(n) == v >> 15 & 1:
            return t, x, n
    return None


def packet_list(data, i):
    packets = []
    while i < len(data):
        header = head(data[i])
        if header is None:
            break
        t, x, n = header
        if i + n >= len(data):
            break
        packets.append((i, t, x, n))
        i += n + 1
    return i, packets


def ranges(data, min_packets=3):
    start = 0
    while start < len(data):
        end, packets = packet_list(data, start)
        if len(packets) >= min_packets:
            yield start, end, packets
            start = end
        else:
            start += 1


def size(v):
    return 32 * (v & 255), 32 * ((v >> 9) & 255)


def registers(payload, *, allow_other=False):
    words = {}
    if payload is not None:
        end, packets = packet_list(payload, 0)
        if end == len(payload) and (allow_other or all(t == 4 for _, t, _, _ in packets)):
            for i, t, reg, count in packets:
                if t == 4:
                    words.update(enumerate(payload[i + 1:i + 1 + count], reg))
    return words


def target(r):
    if all(k in r for k in range(0xe152, 0xe157)):
        return u64(r[0xe155], r[0xe156])
    return None


def vsc_setup(r):
    """Require the complete A530 pipe configuration in the binning stream."""
    keys = [0xbc2, 0xbc3, 0xbc4, *range(0xbd0, 0xc10)]
    if not all(k in r for k in keys) or r.get(0xe140) != r[0xbc2]:
        return
    table = u64(r[0xbc3], r[0xbc4])
    for i in range(16):
        v = r[0xbd0 + i]
        width, height = (v >> 20) & 15, (v >> 24) & 15
        if not width or not height:
            continue
        pipe = u64(r[0xbe0 + 2*i], r[0xbe1 + 2*i])
        yield (pipe, table + 4*i), (size(r[0xbc2]), r[0xc00 + i])


def visibility_extent(read, selected, pipes):
    """Measure nonzero dword extents without assuming size-field units."""
    ends, diffs, last, pad = [], [], 0, []
    for pipe, slot in selected:
        capacity = pipes[pipe, slot][1]
        if not 64 <= capacity <= 16 * 1024**2 or capacity % 4:
            continue
        field, page = read(slot, 1), read(pipe, capacity // 4)
        if field is None or page is None:
            continue
        # End of last nonzero dword, exclusive. A zero may be valid data
        # and a nonzero may be old, so this is only a consistency check.
        end = next((4 * (i + 1) for i in range(len(page)-1, -1, -1) if page[i]), 0)
        ends.append(end)
        diffs.append(field[0] - end)
        last += any(page[-16:])
        # Only check the gap when another selected pipe follows at +64.
        if any(addr == pipe + capacity + 64 for addr, _ in selected):
            gap = read(pipe + capacity, 16)
            if gap is not None:
                pad.append(any(gap))
    return dict(mapped_pipes=len(ends), min_nonzero_end_bytes=min(ends, default=None),
                max_nonzero_end_bytes=max(ends, default=None),
                min_field_minus_end_if_bytes=min(diffs, default=None),
                max_field_minus_end_if_bytes=max(diffs, default=None),
                nonzero_last_64_bytes=last, mapped_gaps=len(pad), nonzero_gaps=sum(pad))


def resolve(r, capacity):
    """Account only the observed single RGBA8 attachment and 1x layout."""
    if not all(k in r for k in (0xe140, 0xe143, 0xe152, 0xe153, 0xe213, 0xe214, 0xe215, 0xe21c)):
        return None
    if r[0xe140] & 0x20000 or r[0xe143] & 3 or r[0xe152] != 0x230 or target(r) != 0:
        return None
    if r[0xe213] not in (0, 4, 15) or r[0xe21c] or not u64(r[0xe214], r[0xe215]):
        return None
    w, h = size(r[0xe140])
    pitch = r[0xe153] * 64
    if not w or not h or pitch != 4*w:
        return None
    count = pitch * h
    return w, h, count, max(capacity - count, 0), max(count - capacity, 0), 'store' if r[0xe213] else 'load'


def draw_layout(read, groups):
    # Only accept the Prism warp layout when the raster, shader and
    # attachment state agree. Keep the result unknown for other layouts.
    if not {1, 2, 20} <= groups.keys():
        return None
    state = {}
    for index in (1, 2, 20):
        state.update(registers(read(*groups[index]), allow_other=index != 20))
    if (target(state) != 0 or state[0xe152] != 0x230 or
            state.get(0xe147) != 15 or state.get(0xe143, 3) & 3 or
            any(state.get(reg) != 0 for reg in (0xe1b2, 0xe1b5, 0xe1c1, 0xe1c4))):
        return None
    return state[0xe153] * 64


def restore_layout(read, payload):
    # The GL driver embeds a call to the restore IB in CP_CONTEXT_SWITCH_YIELD.
    if len(payload) == 11 and head(payload[7]) == (7, 0x3f, 3):
        state = registers(read(u64(payload[8], payload[9]), payload[10]), allow_other=True)
        return state.get(0xe140)
    return None


def gl_transfer(state, rb, capacity):
    # GL supplies the tile dimensions in the restore IB, then submits
    # separate indirect buffers for clear, draw and final store.
    if rb is None or not size(rb)[0] or not size(rb)[1] or rb & (1 << 17):
        return None
    if target(state) != 0 or state[0xe152] != 0x230 or state.get(0xe143, 3) & 3:
        return None
    if state.get(0xe21c) == 0xf2:
        w, h = size(rb)
        if state[0xe153] * 64 == w * 4:
            return ('clear', w, h)
        return None
    if state.get(0xe21c) == 0xf1:
        return resolve({**state, 0xe140: rb, 0xe21c: 0}, capacity)
    return None


def inspect_ib(read, ref, capacity):
    # This driver's primary IB calls one level of secondary IBs. Follow
    # complete calls only. Never recursively chase arbitrary data.
    payload = read(*ref)
    if payload is None:
        return None
    end, packets = packet_list(payload, 0)
    if end != len(payload):
        return None
    regs, groups, resolves, draws = {}, {}, [], 0
    for i, kind, opcode, n in packets:
        data = payload[i + 1:i + 1 + n]
        if kind == 4:
            regs.update(enumerate(data, opcode))
        elif opcode == 0x46 and n and data[0] & 255 == 0x1e:
            if regs.get(0xe21c) in (0xf1, 0xf2):
                resolves.append(regs.copy())
            else:
                resolves.append(resolve(regs, capacity))
        elif opcode == 0x38:
            draws += 1
        elif opcode == 0x43 and n % 3 == 0:
            for j in range(0, n, 3):
                flags = data[j]
                group = (flags >> 24) & 63
                if flags & (1 << 18):
                    groups.clear()
                elif flags & (1 << 17):
                    groups.pop(group, None)
                elif flags & 65535:
                    groups[group] = (u64(data[j + 1], data[j + 2]), flags & 65535)
    return groups, resolves, draws, regs


def rows(counts, fields):
    return [dict(zip(fields, item), references=n) for item, n in sorted(counts.items())]


def summarize(files, capacity):
    """Return typed counts and dimensions only. Do not expose program data."""
    if capacity <= 0:
        raise ValueError('use the measured GMEM capacity')
    read = reader(files)
    seen, pipes, cache, transfers, direct = set(), {}, {}, Counter(), Counter()
    touched, pairs = set(), set()
    clears, gl_pairs, bypass_clears, gl_bins = Counter(), 0, 0, set()
    matched_draws, pending_bins = 0, set()
    unresolved_calls = unknown_resolves = bin_calls = 0
    for page in files.values():
        for start, end, packets in ranges(page):
            regs, writes, calls, mask = {}, {}, {}, None
            current_bin, draw_pitch = None, None
            mode, restored, gl_target, pending_clear, gl_draw = 0, None, None, None, False
            for i, kind, op, n in packets:
                p = page[i + 1:i + 1 + n]
                if kind == 4:
                    regs.update(enumerate(p, op))
                elif op == 0x6c and n == 8:
                    mode = p[0]
                    current_bin = None
                    restored, gl_target, pending_clear, gl_draw = None, None, None, False
                elif op == 0x6b and mode == 3:
                    restored = restore_layout(read, p)
                elif op == 0x18 and n == 1:
                    mask = p[0]
                elif op == 0x46 and n and p[0] & 255 == 0x2c:
                    pipes.update(vsc_setup(regs))
                elif op == 0x2f and n == 5:
                    current_bin = u64(p[1], p[2]), u64(p[3], p[4])
                    seen.add(current_bin)
                    draw_pitch = None
                    bin_calls += 1
                elif op == 0x3d and n > 2:
                    dst = u64(p[0], p[1])
                    writes.setdefault(dst, []).append((i, p[2:]))
                elif op == 0x3f and n == 3:
                    ref = u64(p[0], p[1]), p[2]
                    if ref not in cache:
                        cache[ref] = inspect_ib(read, ref, capacity)
                    if cache[ref] is None:
                        unresolved_calls += 1
                        gl_target, gl_draw, pending_clear = None, False, None
                        continue
                    groups, resolves, draws, state = cache[ref]
                    if not resolves and target(state) is not None:
                        gl_target = state
                    if draws and gl_target is not None:
                        fmt = gl_target[0xe152]
                        pitch = gl_target[0xe153] * 64
                        if (mode == 1 and regs.get(0xe140, 0) & (1 << 17) and
                                regs.get(0xe0ea) == 0 and 0xe0eb in regs and
                                target(gl_target) and fmt in (0x1330, 0xb30)):
                            br = regs[0xe0eb]
                            w, h = 1 + (br & 65535), 1 + (br >> 16)
                            if pitch == w * 4:
                                direct[w, h] += 1
                        if (mode == 3 and pending_clear and target(gl_target) == 0 and
                                fmt in (0x1230, 0xa30) and pitch == 4 * pending_clear[0] and
                                all(gl_target.get(k) == 0 for k in (0xe1b2, 0xe1b5, 0xe1c1))):
                            gl_draw = True
                    if current_bin and draws and (mask is None or mask & 1 << 20):
                        draw_pitch = draw_layout(read, groups)
                    for result in resolves:
                        if isinstance(result, dict):
                            if (result.get(0xe140) == 0x20000 and result.get(0xe21c) == 0xf2
                                    and target(result)):
                                bypass_clears += 1
                                continue
                            result = gl_transfer(result, restored, capacity)
                            if result and result[0] == 'clear':
                                pending_clear = result[1:]
                                clears[pending_clear] += 1
                                continue
                            if gl_draw and result and pending_clear == result[:2] and result[-1] == 'store':
                                gl_pairs += 1
                                if current_bin:
                                    gl_bins.add(current_bin)
                            pending_clear, gl_draw = None, False
                        if result:
                            transfers[result] += 1
                            if current_bin and draw_pitch == result[0] * 4:
                                matched_draws += 1
                                pending_bins.add(current_bin)
                        else:
                            unknown_resolves += 1
                        current_bin = None
                    # This driver uses group 19 for direct MRTs and 20 for
                    # GMEM. Require the mask, BYPASS and direct state to agree.
                    if not (draws and 19 in groups and mask and mask & 1 << 19 and not mask & 1 << 20):
                        continue
                    if not (regs.get(0xe140, 0) & (1 << 17) and regs.get(0xe0ea) == 0 and 0xe0eb in regs):
                        continue
                    dst, length = groups[19]
                    state = read(dst, length)
                    r = registers(state)
                    if not target(r) or r[0xe152] != 0x330:
                        continue
                    br = regs[0xe0eb]
                    direct[1 + (br & 0xffff), 1 + (br >> 16)] += 1
                    calls.setdefault((ref, dst, length), []).append(i)
            for (ref, dst, length), sites in calls.items():
                if len(sites) != 2 or len(writes.get(dst, ())) != 1:
                    continue
                pos, update = writes[dst][0]
                if sites[0] < pos < sites[1] and len(update) == length and update == read(dst, length):
                    touched.add(dst)
                    mrt = registers(update)
                    stride = mrt[0xe154] * 64
                    if stride and 0xe243 in mrt and 0xe244 in mrt:
                        pairs.add((target(mrt), u64(mrt[0xe243], mrt[0xe244]), stride))
    # Some templates are never selected. Use them only to check the
    # spacing of color and flag planes for a separately identified write.
    second = set()
    for page in files.values():
        for _, _, packets in ranges(page):
            previous = None
            for current, following in zip(packets, packets[1:]):
                i, kind, op, n = current
                j, kind2, op2, count = following
                if (kind, op, n, kind2, op2, count) != (4, 0xe152, 5, 4, 0xe243, 4):
                    continue
                fmt, pitch, stride, lo, hi = page[i + 1:i + 6]
                base = u64(lo, hi)
                flags = u64(page[j + 1], page[j + 2])
                span = stride * 64
                if ((base, flags, span) in pairs and
                        previous == (fmt, pitch, span, base - span, flags - span)):
                    second.add((base, flags, span))
                previous = fmt, pitch, span, base, flags
    # One snapshot per physical size-table entry, even with many calls.
    selected = seen.intersection(pipes)
    entries = {slot for _, slot in selected}
    words = [read(slot, 1) for slot in entries]
    values = [entry[0] for entry in words if entry is not None]
    return dict(
        mappings=len(files),
        direct=rows(direct, ('width', 'height')),
        resolve=rows(transfers, ('width', 'height', 'color_bytes', 'headroom_bytes', 'excess_bytes', 'operation')),
        gmem_bytes=capacity,
        gl_fast_clear=rows(clears, ('width', 'height')),
        gl_clear_draw_store=gl_pairs,
        gl_bins_with_matched_vsc=len(gl_bins.intersection(selected)),
        gl_bypass_clears=bypass_clears,
        single_color_draw_resolve_pairs=matched_draws,
        single_color_bins_with_matched_vsc=len(pending_bins.intersection(selected)),
        unsupported_resolves=unknown_resolves,
        unavailable_ib_references=unresolved_calls,
        modified_between_direct_calls=len(touched),
        unique_second_layer_targets=len(second),
        matched_strides_bytes=sorted({entry[2] for entry in second}),
        visibility_extent=visibility_extent(read, selected, pipes),
        vsc=dict(bin_references=bin_calls, unmatched_pairs=len(seen - selected),
                 geometry=rows(Counter((*pipes[k][0], pipes[k][1]) for k in selected),
                               ('width', 'height', 'pipe_capacity_bytes')),
                 unique_entries=len(entries), mapped_entries=len(values),
                 min_size_field=min(values, default=None), max_size_field=max(values, default=None)))


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('capture', type=Path)
    parser.add_argument('--gmem-bytes', type=int, required=True)
    args = parser.parse_args()
    print(json.dumps(summarize(readfiles(args.capture), args.gmem_bytes), indent=2))
