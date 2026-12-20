# SPDX-License-Identifier: GPL-2.0-only
import json
import struct
import tempfile
import unittest
from pathlib import Path

from tile_packets import head, ranges, reader, readfiles, summarize, visibility_extent


def parity(n):
    return 1 - bin(n).count('1') % 2


def p4(reg, *v):
    return [0x40000000 | parity(reg) << 27 | reg << 8 | parity(len(v)) << 7 | len(v), *v]


def p7(op, *v):
    return [0x70000000 | parity(op) << 23 | op << 16 | parity(len(v)) << 15 | len(v), *v]


def call(addr, ib):
    return p7(0x3f, addr, 0, len(ib))


def group(number, addr, data):
    return p7(0x43, number << 24 | len(data), addr, 0)


def fixture(*, msaa=0, mode=15, mask=15, depth=0, size_addr=0x9000):
    ctrl = 12 | 20 << 9
    raster = p4(0xe143, 4)
    shader = p4(0xe147, mask)
    mrt = p4(0xe152, 0x230, 24, 0, 0, 0)
    state = mrt + p4(0xe1b2, depth, 0, 0, 0) + p4(0xe1c1, 0, 0, 0, 0)
    draw = group(1, 0x4000, raster) + group(2, 0x5000, shader)
    draw += group(20, 0x6000, state) + p7(0x38, 0, 1, 3)
    store = mrt + p4(0xe140, ctrl) + p4(0xe143, msaa)
    store += p4(0xe213, mode, 0xabc000, 1) + p4(0xe21c, 0) + p7(0x46, 0x1e)
    main = p4(0xe140, ctrl) + p4(0xbc2, ctrl, 0x9000, 0)
    main += p4(0xbd0, 0x1100000, *([0]*15))
    main += p4(0xbe0, 0x8000, 0, *([0]*30)) + p4(0xc00, *([262144]*16))
    main += p7(0x46, 0x2c)
    main += (p7(0x2f, 65536, 0x8000, 0, size_addr, 0) + call(0x2000, draw) + call(0x3000, store))*2
    return {0x1000: main, 0x2000: draw, 0x3000: store, 0x4000: raster,
            0x5000: shader, 0x6000: state, 0x9000: [36]}


def direct(*, enabled=True, restore=False, second=True):
    def target(offset):
        color = p4(0xe152, 0x330, 40, 32, 0x100000 + offset, 0)
        return color + p4(0xe243, 0xf0000 + offset, 0, 1, 32)

    first = target(0)
    last = target(2048)
    state = group(19, 0x3000, last) + p7(0x38, 0, 1, 3)
    stream = p7(0x18, 1 << 19 if enabled else 1 << 20)
    stream += p4(0xe140, 1 << 17) + p4(0xe0ea, 0, 719 << 16 | 639)
    stream += call(0x2000, state) + p7(0x3d, 0x3000, 0, *last) + call(0x2000, state)
    if restore:
        stream += p7(0x3d, 0x3000, 0, *first)
    return {0x1000: stream, 0x2000: state, 0x3000: first if restore else last,
            0x4000: first + last if second else first}


class TilePackets(unittest.TestCase):
    def test_invalid_packet(self):
        for p in (p4(0xe140, 0x280c), p7(0x46, 0x1e)):
            self.assertIsNotNone(head(p[0]))
            self.assertIsNone(head(p[0] ^ 1))
            self.assertFalse(list(ranges(p*2 + p[:1])))
            self.assertEqual(len(list(ranges(p*3 + p[:1]))), 1)

    def test_private_maps(self):
        with tempfile.TemporaryDirectory() as temp:
            root = Path(temp)
            (root / 'ignore.bin').write_bytes(b'none')
            (root / '1000.bin').write_bytes(struct.pack('<II', 1, 2))
            self.assertEqual(list(readfiles(root)[4096]), [1, 2])
            (root / '1004.bin').write_bytes(bytes(8))
            with self.assertRaises(ValueError):
                readfiles(root)

    def test_vsc_and_store(self):
        r = summarize(fixture(), 1048576)
        self.assertEqual(r['resolve'], [dict(width=384, height=640, color_bytes=983040,
                                              headroom_bytes=65536, excess_bytes=0, operation='store', references=2)])
        self.assertEqual(r['single_color_draw_resolve_pairs'], 2)
        self.assertEqual(r['vsc']['mapped_entries'], 1)
        self.assertEqual(r['vsc']['max_size_field'], 36)
        self.assertEqual(r['vsc']['geometry'][0]['pipe_capacity_bytes'], 262144)
        self.assertNotIn(str(0xabc000), json.dumps(r))

    def test_capacity_and_load(self):
        r = summarize(fixture(mode=0), 983000)
        self.assertEqual(r['resolve'][0]['operation'], 'load')
        self.assertEqual(r['resolve'][0]['excess_bytes'], 40)

    def test_extent(self):
        pipes = {(0x2000, 0x1000): ((384, 640), 128), (0x20c0, 0x1004): ((384, 640), 128)}
        f = {0x1000: [36, 12], 0x2000: [1]*8 + [0]*40 + [1] + [0]*31}
        v = visibility_extent(reader(f), set(pipes), pipes)
        self.assertEqual((v['mapped_pipes'], v['mapped_gaps']), (2, 1))
        self.assertEqual((v['min_nonzero_end_bytes'], v['max_nonzero_end_bytes']), (4, 32))
        self.assertEqual((v['min_field_minus_end_if_bytes'], v['max_field_minus_end_if_bytes']), (4, 8))
        self.assertEqual((v['nonzero_last_64_bytes'], v['nonzero_gaps']), (0, 0))
        f[0x2000][31] = f[0x2000][32] = 1
        v = visibility_extent(reader(f), set(pipes), pipes)
        self.assertEqual((v['nonzero_last_64_bytes'], v['nonzero_gaps']), (1, 1))

    def test_partial(self):
        f = fixture()
        del f[0x3000], f[0x9000]
        r = summarize(f, 1048576)
        self.assertEqual(r['resolve'], [])
        self.assertEqual(r['unavailable_ib_references'], 2)
        self.assertIsNone(r['vsc']['max_size_field'])
        self.assertEqual(summarize(fixture(size_addr=0x9004), 1048576)['vsc']['unmatched_pairs'], 1)

    def test_unknown_layout(self):
        for option in (dict(depth=1), dict(mask=255), dict(msaa=1), dict(mode=7)):
            self.assertEqual(summarize(fixture(**option), 1048576)['single_color_draw_resolve_pairs'], 0)

    def test_replay(self):
        r = summarize(direct(), 1048576)
        self.assertEqual(r['direct'], [dict(width=640, height=720, references=2)])
        self.assertEqual(r['modified_between_direct_calls'], 1)
        self.assertEqual(r['matched_strides_bytes'], [2048])
        self.assertEqual(summarize(direct(second=False), 1048576)['unique_second_layer_targets'], 0)
        self.assertEqual(summarize(direct(enabled=False), 1048576)['direct'], [])
        self.assertEqual(summarize(direct(restore=True), 1048576)['modified_between_direct_calls'], 0)


def gl_fixture(*, restore=True, clear_flags=0xf2):
    raster = p4(0xe140, 12 | 20 << 9)
    prefix = p4(0xe152, 0x230, 24, 0, 0, 0) + p4(0xe143, 0)
    clear = prefix + p4(0xe21c, clear_flags) + p7(0x46, 0x1e)
    state = p4(0xe152, 0x1230, 24, 0, 0, 0) + p4(0xe1b2, 0, 0, 0, 0) + p4(0xe1c1, 0)
    draw = p7(0x38, 0, 1, 3)
    store = prefix + p4(0xe21c, 0xf1) + p4(0xe213, 15, 0x40000, 0) + p7(0x46, 0x1e)
    main = p7(0x6c, 3, *([0]*7))
    if restore:
        main += p7(0x6b, *([0]*7), *call(0x2000, raster))
    for addr, payload in [(0x3000, clear), (0x4000, state), (0x5000, draw), (0x6000, store)]:
        main += call(addr, payload)
    main += p7(0x6c, 1, *([0]*7)) + p4(0xe140, 1 << 17) + p4(0xe0ea, 0, 719 << 16 | 639)
    direct = p4(0xe152, 0x1330, 40, 0, 0x80000, 0)
    main += call(0x7000, direct) + call(0x5000, draw)
    return {0x1000: main, 0x2000: raster, 0x3000: clear, 0x4000: state,
            0x5000: draw, 0x6000: store, 0x7000: direct}


class GlTiles(unittest.TestCase):
    def test_gl_split(self):
        r = summarize(gl_fixture(), 1048576)
        self.assertEqual(r['gl_fast_clear'], [dict(width=384, height=640, references=1)])
        self.assertEqual(r['resolve'][0]['color_bytes'], 983040)
        self.assertEqual(r['gl_clear_draw_store'], 1)
        self.assertEqual(r['direct'], [dict(width=640, height=720, references=1)])

    def test_missing_layout(self):
        r = summarize(gl_fixture(restore=False), 1048576)
        self.assertEqual(r['gl_clear_draw_store'], 0)
        self.assertEqual(r['unsupported_resolves'], 2)

    def test_unknown_clear(self):
        r = summarize(gl_fixture(clear_flags=0xf6), 1048576)
        self.assertFalse(r['gl_fast_clear'])
        self.assertEqual(r['gl_clear_draw_store'], 0)


if __name__ == '__main__':
    unittest.main()
