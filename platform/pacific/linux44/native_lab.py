"""Pack a private, headless bionic test and its runtime dependencies."""
from pathlib import Path
import re
import struct

from check import require, tree

MIB = 1 << 20
INITRD_START = 0x82200000
MAX_PACKED = 16*MIB
MAX_RAW = 48*MIB


def check_span(trees, size):
    # On the EVT, LK relocates the compressed initrd here. Keep a 2 MiB
    # gap to the first fixed reservation. The expanded cpio is in RAMFS.
    require(0 < size <= MAX_PACKED, "compressed native image exceeds budget")
    end = INITRD_START + ((size+4095) & ~4095)
    for blob in trees:
        nodes = tree(blob)
        root = nodes['/reserved-memory']
        require(all(root[k] == b'\0\0\0\2' for k in ('#address-cells', '#size-cells')),
                "unexpected reserved memory format")
        boundary = False
        for path, attrs in nodes.items():
            if not path.startswith('/reserved-memory/') or 'reg' not in attrs:
                continue
            for addr, length in struct.iter_unpack('>QQ', attrs['reg']):
                if length and addr + length > INITRD_START:
                    require(addr >= end + 2*MIB, "native initrd too near " + path)
                    boundary |= addr == 0x83400000
        require(boundary, "unrecognized Pacific RAM layout")


def validate_elf(data, name):
    require(len(data) >= 64 and data[:6] == b'\x7fELF\x02\x01' and
            struct.unpack_from('<HH', data, 16) == (3,183), 'expected ARM64 PIE/DSO: ' + name)
    off, = struct.unpack_from('<Q', data, 32)
    step, count = struct.unpack_from('<HH', data, 54)
    require(step == 56 and count and off+step*count <= len(data), 'invalid program headers')
    interp = []
    for index in range(count):
        kind, _, start, _, _, size = struct.unpack_from('<II4Q', data, off+step*index)
        if kind == 3:
            interp.append(data[start:start+size])
    if name == 'probe':
        require(interp == [b'/system/bin/linker64\0'], 'wrong dynamic interpreter')


def stage(src, root):
    spec = ['dir /system 0755 0 0', 'dir /system/bin 0755 0 0', 'dir /system/lib64 0755 0 0',
            'dir /system/vendor 0755 0 0', 'dir /system/vendor/lib64 0755 0 0',
            'dir /system/vendor/lib64/egl 0755 0 0', 'dir /system/lib64/hw 0755 0 0',
            'slink /vendor /system/vendor 0777 0 0', 'dir /tmp 0700 2000 2000',
            'nod /dev/zero 0666 0 0 c 1 5', 'nod /dev/random 0444 0 0 c 1 8']
    entries = sorted(src.iterdir())
    require({'probe','linker64','libc.so','libdl.so'} <= {p.name for p in entries},
            "missing dynamic test, linker or libc")
    total = 0
    for f in entries:
        require(f.is_file() and not f.is_symlink(), "only regular files in native directory")
        name = f.name
        binary = name in ('probe', 'linker64')
        require(binary or re.fullmatch(r'[A-Za-z0-9_+.\-]+\.so',name), 'bad file name')
        total += f.stat().st_size
        require(total < MAX_RAW, "native payload too large")
        data = f.read_bytes()
        validate_elf(data, name)
        (root / name).write_bytes(data)
        dest = 'bin' if binary else 'lib64'
        if name.endswith('_adreno.so') or name == 'eglSubDriverAndroid.so':
            dest = 'vendor/lib64/egl'
        if name in ('gralloc.msm8996.so', 'gralloc.default.so'):
            dest = 'lib64/hw'
        mode = '0755' if binary else '0644'
        spec.append(f'file /system/{dest}/{name} {name} {mode} 0 0')
    return '\n'.join(spec)+'\n'
