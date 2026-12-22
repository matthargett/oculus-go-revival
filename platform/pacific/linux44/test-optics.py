#!/usr/bin/env python3
"""Validate local calibration ingestion with a synthetic v6 mesh."""
import struct
import unittest
from optics import vertices


def synthetic():
    header = struct.pack('<8I4f6I', 0x56347806, 0, 0, 0, 0, 0, 32, 32,
                         .0635, 0., .12096, .06804, 2560, 1440, 1024, 1024, 90, 90)
    data = bytearray(header)
    for j in range(33):
        for i in range(66):
            x = (i%33*40 - (608 if i < 33 else 672)) / 824
            y = (j*45 - 720) / 824
            data += struct.pack('<6f', x, y, x, y, x, y)
    return data


class TestOptics(unittest.TestCase):
    def test_bounds(self):
        buf = synthetic()
        self.assertEqual(vertices(buf), buf[72:])
        for bad in [buf[:-1], buf + b'X', buf[72:]]:
            self.assertRaises(ValueError, vertices, bad)

    def test_bad_header_and_vertices(self):
        for offset, kind, value in [(0,'I',0x56347807), (24,'I',33), (32,'f',.064),
                                    (44,'f',0), (48,'I',720), (64,'I',110),
                                    (72,'f',float('nan')), (80,'f',float('inf')),
                                    (72+24,'f',-2.), (76+66*24,'f',-4.)]:
            buf = synthetic()
            struct.pack_into('<'+kind, buf, offset, value)
            self.assertRaises(ValueError, vertices, buf)

    def test_horizontal_shift(self):
        buf = synthetic()
        for index in range(33*66):
            offset = 72+index*24
            x, = struct.unpack_from('<f', buf, offset)
            struct.pack_into('<f', buf, offset, x+.01)
        self.assertRaises(ValueError, vertices, buf)


if __name__ == '__main__':
    unittest.main()
