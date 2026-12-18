#!/usr/bin/env python3
"""Test the Pacific bionic payload boundaries without private binaries."""
import struct
from pathlib import Path
import tempfile
import unittest
from unittest.mock import patch

import native_lab as lab


def elf(interpreter=b'/system/bin/linker64\0'):
    data = bytearray(120)
    data[:6] = b'\x7fELF\x02\x01'
    struct.pack_into('<HH', data, 16, 3, 183)
    struct.pack_into('<Q', data, 32, 64)
    struct.pack_into('<HH', data, 54, 56, 1)
    struct.pack_into('<II4Q', data, 64, 3, 0, 120, 0, 0, len(interpreter))
    return bytes(data) + interpreter


def reserved(start):
    cells = struct.pack('>I', 2)
    return {'/reserved-memory': {'#address-cells': cells, '#size-cells': cells},
            '/reserved-memory/display': {'reg': struct.pack('>QQ', 0x83400000, 4096)},
            '/reserved-memory/other': {'reg': struct.pack('>QQ', start, 4096)}}


class NativeTests(unittest.TestCase):
    def setUp(self):
        tmp = tempfile.TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        self.root = Path(tmp.name)
        self.src = self.root / 'payload'
        self.src.mkdir()
        for name in ['probe', 'linker64', 'libc.so', 'libdl.so', 'gralloc.default.so',
                     'libEGL_adreno.so', 'eglSubDriverAndroid.so']:
            (self.src / name).write_bytes(elf())

    def test_layout(self):
        spec = lab.stage(self.src, self.root)
        for dest in ('bin/probe probe', 'lib64/hw/gralloc.default.so gralloc.default.so',
                     'vendor/lib64/egl/eglSubDriverAndroid.so eglSubDriverAndroid.so',
                     'vendor/lib64/egl/libEGL_adreno.so libEGL_adreno.so'):
            self.assertIn('file /system/' + dest, spec)

    def test_linker(self):
        (self.src / 'linker64').unlink()
        self.assertRaises(ValueError, lab.stage, self.src, self.root)

    def test_invalid(self):
        for bad in [elf(b'/bin/sh\0'), elf()[:119], b'abc',
                    elf()[:18] + b'\x3e\0' + elf()[20:]]:
            self.assertRaises(ValueError, lab.validate_elf, bad, 'probe')

    def test_reject_extra_files(self):
        for name in ('private.img', 'bad name.so', 'bad\nfile.so'):
            p = self.src / name
            p.write_bytes(elf())
            self.assertRaises(ValueError, lab.stage, self.src, self.root)
            p.unlink()
        (self.src / 'libalias.so').symlink_to('libdl.so')
        self.assertRaises(ValueError, lab.stage, self.src, self.root)

    def test_raw_size(self):
        with patch.object(lab, 'MAX_RAW', 100):
            self.assertRaises(ValueError, lab.stage, self.src, self.root)

    def test_each_tree(self):
        with patch.object(lab, 'tree', side_effect=reserved):
            valid = 0x84000000
            lab.check_span([valid, valid], lab.MAX_PACKED)
            for size in (0, lab.MAX_PACKED+1):
                self.assertRaises(ValueError, lab.check_span, [valid, valid], size)
            for start in (lab.INITRD_START-16, 0x833fffff):
                self.assertRaises(ValueError, lab.check_span, [valid, start], lab.MAX_PACKED)


if __name__ == '__main__':
    unittest.main()
