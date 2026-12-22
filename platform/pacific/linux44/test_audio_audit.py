# SPDX-License-Identifier: GPL-2.0-only
"""Negative host cases with synthetic mixer controls and firmware metadata."""
import struct
import unittest
from xml.etree import ElementTree as ET

from audio_audit import cells, endpoint, firmware, route


class AudioAudit(unittest.TestCase):
    def test_phandle(self):
        nodes = {"a": {"phandle": cells(7)}, "b": {"phandle": cells(8)}}
        self.assertIs(endpoint(nodes, cells(7)), nodes["a"])
        for ref in (cells(0), cells(9), cells(7, 0)):
            with self.assertRaises(ValueError):
                endpoint(nodes, ref)
        nodes["b"]["phandle"] = cells(7)
        with self.assertRaises(ValueError):
            endpoint(nodes, cells(7))
        del nodes["b"]
        nodes["a"]["status"] = b"disabled\0"
        with self.assertRaises(ValueError):
            endpoint(nodes, cells(7))

    def test_reject_mixed_routes(self):
        control = '<ctl name="SLIM RX2 MUX" value="AIF4_PB"/>'
        def check(body):
            root = ET.fromstring('<mixer><path name="headphones">' + body + '</path></mixer>')
            route(root, "headphones", {"SLIM RX2 MUX": "AIF4_PB"})
        check(control)
        for body in (control + '<path name="speaker"/>', control + control,
                     control.replace('AIF4_PB', 'AIF_MIX1_PB'), control + '<ctl name="extra" value="1"/>'):
            with self.subTest(body=body), self.assertRaises(ValueError):
                check(body)

    def setUp(self):
        self.mdt = bytearray(52 + 11*32)
        self.mdt[:7] = b"\x7fELF\x01\x01\x01"
        struct.pack_into("<I", self.mdt, 28, 52)
        struct.pack_into("<HH", self.mdt, 42, 32, 11)
        self.files = {"vendor/firmware/adsp.mdt": self.mdt}
        for i in range(2, 11):
            length = 0 if i in (7, 10) else 8
            struct.pack_into("<8I", self.mdt, 52+32*i, 1, 0, 0, i*4096, length, 4096, 1 << 27, 4096)
            if length:
                self.files[f"vendor/firmware/adsp.b{i:02d}"] = bytes(length)

    def test_only_file_backed_segments(self):
        self.assertEqual(firmware(self.files.__getitem__), (len(self.mdt)+7*8, 8, 9*4096))

    def test_truncation(self):
        self.files["vendor/firmware/adsp.b08"] = bytes(7)
        with self.assertRaisesRegex(ValueError, "b08"):
            firmware(self.files.__getitem__)

    def test_segment_bounds(self):
        for field, value in ((3, 9*4096), (3, 0x4000000), (3, 0xfffffff0), (6, 0)):
            with self.subTest(field=field, value=value), self.assertRaises(ValueError):
                bad = self.mdt.copy()
                struct.pack_into("<I", bad, 52+32*10+4*field, value)
                files = dict(self.files)
                files["vendor/firmware/adsp.mdt"] = bad
                firmware(files.__getitem__)


if __name__ == "__main__":
    unittest.main()
