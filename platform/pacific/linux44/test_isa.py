# SPDX-License-Identifier: GPL-2.0-only
from array import array
from struct import pack, unpack
from unittest import TestCase, main

from isa import correlate, end, inspect, mem, program
from tile_packets import odd

LDP = 0xc086001803820001
STP = 0xc1425b5001803e02
LDLV = 0xd7c6001103c00000
END = 0x0300000000000000


def ops(*words):
    return pack('<16Q', *words, *([0] * (16 - len(words))))


def p4(reg, *values):
    n = len(values)
    return [0x40000000 | odd(reg) << 27 | reg << 8 | odd(n) << 7 | n, *values]


def p7(op, *values):
    n = len(values)
    return [0x70000000 | odd(op) << 23 | op << 16 | odd(n) << 15 | n, *values]


def fragment(start, full, private, constants):
    packets = p4(0xe5c0, full << 10 | 2 << 4)
    packets += p4(0xe5c3, start | 3, 5, private, 0, 6, private * 4)
    packets += p7(0x30, 12 << 18 | 2 << 16 | 1 << 22, constants | 1, 5)
    return packets


class TestISA(TestCase):
    def test_shared_scratch(self):
        images = [(128, ops(LDP, END)), (256, ops(END)), (8192, bytes(2048))]
        def stage(kind, addr, base):
            return dict(stage=kind, addr=addr, full=14, half=2,
                        pvt_per_item=512, pvt_total=4096, pvt_base=base)
        vs = stage('vs', 128, 8192)
        fs = stage('fs', 256, 8192)
        field = 'pvt_same_base_other_stage'
        for other, expected in ((8192, True), (16384, False), (0, None), (None, None)):
            rows = correlate(images, [vs, dict(fs, pvt_base=other)])
            for row in rows:
                self.assertIs(row[field], expected)
                self.assertNotIn('pvt_base', row)
        rows = correlate(images, [vs, fs])
        self.assertEqual(rows[0]['pvt_mapping_bytes'], 2048)
        self.assertEqual(rows[0]['counts']['ldp'], 0)
        for r in correlate(images, [vs, fs, dict(vs, pvt_base=16384)]):
            self.assertIsNone(r[field])

    def test_cat6(self):
        self.assertEqual(mem(LDP), ('ldp', 'u32', 8, 0, 3))
        self.assertEqual(mem(STP), ('stp', 'f32', 45, -176, 1))
        self.assertEqual(mem(0xc1465b000180022a), ('stp', 'u32', 45, 256, 1))
        self.assertEqual(mem(0xc042000201808019), ('ldl', 'f32', 2, 12, 1))
        self.assertEqual(mem(0xc102171004800000), ('stl', 'f32', 11, 16, 4))
        self.assertEqual(mem(LDLV), ('ldlv', 'u32', None, 0, 3))
        self.assertFalse(mem(END))
        for x in (LDP ^ 1, STP ^ 1, LDLV ^ 1):
            with self.assertRaises(ValueError):
                mem(x)

    def test_compare_operands(self):
        cmp = (2 << 61) | (5 << 53) | (5 << 48) | 0x001d001d
        step_a, step_b, repeat = 1 << 43, 1 << 51, 2 << 40
        # Both widths, unequal NOP bits, fixed and incrementing repeats.
        matches = (cmp, cmp | (1 << 52), cmp | step_b, cmp | repeat,
                   cmp | repeat | step_a | step_b)
        # Different component, modifier, condition, and mismatched stepping.
        others = (cmp ^ 1, cmp ^ (1 << 31), cmp ^ (1 << 48),
                  cmp | repeat | step_a, cmp | repeat | step_b)
        for word in matches + others:
            counts = program(ops(word, END))['opcode_slots']
            self.assertEqual(counts['cmps.f'], 1)
            self.assertEqual(counts['cmps.f_same_src_cond5'], int(word in matches))
        for word in (cmp ^ (1 << 53), cmp ^ (1 << 61)):
            self.assertEqual(program(ops(word, END))['opcode_slots']['cmps.f_same_src_cond5'], 0)

    def test_opcode_slots(self):
        compare = (2 << 61) | (5 << 53)
        select = (3 << 61) | (9 << 55)
        mad = (3 << 61) | (7 << 55)
        alternate = 1 << 13
        repeated = 3 << 40
        words = ops(compare, compare | (1 << 52), select | repeated, mad | repeated,
                    select | alternate, mad | alternate, END) + ops(compare)
        self.assertEqual(program(words)['opcode_slots'],
                         {'cmps.f': 2, 'cmps.f_same_src_cond5': 0, 'sel.b32': 1, 'mad.f32': 1})
        self.assertEqual(program(words)['arithmetic']['mad.f32'], 4)

    def test_arithmetic(self):
        full = (2 << 61) | (1 << 52)
        mad = (3 << 61) | (7 << 55)
        words = ops(full, full | (3 << 53), full | (9 << 53) | (2 << 40),
                    mad | (1 << 40), mad | (1 << 13), 2 << 61, END)
        self.assertEqual(program(words)['arithmetic'],
                         {'add.f': 1, 'mul.f': 1, 'floor.f': 3, 'mad.f32': 2})

    def test_bounds(self):
        for data in (bytes(127), bytes(128), b'', ops(END, END), ops(END, 1),
                     ops(END)[:-8], ops(END) + ops(END)):
            with self.assertRaises(ValueError):
                program(data)
        self.assertFalse(end(END + 1))
        self.assertTrue(end(END))
        self.assertEqual(program(ops(LDLV, END) + ops(LDP))['counts']['ldp'], 0)

    def test_two_shaders(self):
        packets = fragment(0x2000, 20, 0, 0x2080) + fragment(0x2100, 12, 2, 0x2180)
        # First constant bank intentionally contains bytes that decode as
        # private stores. Only the second program has private accesses.
        code = ops(LDLV, END) + ops(STP) + ops(LDP, STP, END) + bytes(128)
        records = inspect({0x1000: array('I', packets),
                           0x500002000: array('I', unpack('<128I', code))})
        self.assertEqual(len(records), 2)
        a, b = sorted(records, key=lambda r: r['slots'])
        self.assertEqual(a['full'], 20)
        self.assertEqual(a['pvt_per_item'], 0)
        self.assertEqual(a['counts']['ldlv'], 1)
        self.assertEqual(a['counts']['stp'], 0)
        self.assertEqual(b['full'], 12)
        self.assertEqual(b['half'], 2)
        self.assertEqual(b['pvt_per_item'], 1024)
        self.assertEqual(b['pvt_total'], 32768)
        self.assertEqual(b['counts']['ldp'], 1)
        self.assertEqual(b['counts']['stp'], 1)
        for r in records:
            self.assertTrue(r['constants_boundary'])
            self.assertNotIn('addr', r)
            self.assertNotIn('reason', r)

    def test_missing_or_ambiguous(self):
        q = dict(stage='fs', addr=128, full=6, half=1, pvt_per_item=0, pvt_total=0)
        m = [(128, ops(END) + bytes(256))]
        self.assertFalse(correlate(m, [q, q])[0]['constants_boundary'])
        absent = dict(q, pvt_per_item=None, pvt_total=None)
        row = correlate(m, [absent])[0]
        self.assertIsNone(row['pvt_total'])
        self.assertIsNone(row['pvt_per_item'])
        self.assertNotIn('reason', row)
        for images, rows in (
                ([], [q]), (m * 2, [q]), (m, [dict(q, addr=136)]),
                ([(128, ops(END) + ops(STP))], [q]),
                (m, [q, dict(q, full=9)]), (m, [dict(q, pvt_total=None)]),
                (m, [dict(q, constants=[384])])):
            self.assertIn('reason', correlate(images, rows)[0])
        with self.assertRaises(ValueError):
            correlate(m, [])


if __name__ == '__main__':
    main()
