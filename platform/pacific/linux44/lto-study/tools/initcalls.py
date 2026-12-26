#!/usr/bin/env python3
"""Print the initcall function order stored in a (non-relocatable) arm64 vmlinux."""
import os, struct, subprocess, sys, re
K = os.environ['K']
def main(vmlinux):
    nm = subprocess.run([K + '/llvm/bin/llvm-nm', '-n', vmlinux], capture_output=True, text=True, check=True).stdout
    syms = {}; byaddr = {}
    for l in nm.splitlines():
        a = l.split()
        if len(a) != 3: continue
        addr = int(a[0], 16); syms[a[2]] = addr
        if a[1] in 'tT':
            byaddr.setdefault(addr, []).append(a[2])
    data = open(vmlinux, 'rb').read()
    # section headers
    shoff, = struct.unpack_from('<Q', data, 0x28)
    shentsize, shnum = struct.unpack_from('<HH', data, 0x3A)
    secs = []
    for i in range(shnum):
        name, typ, flags, addr, off, size = struct.unpack_from('<IIQQQQ', data, shoff + i * shentsize)
        secs.append((addr, off, size, typ))
    def read(addr, n):
        for a, off, size, typ in secs:
            if typ != 8 and a <= addr and addr + n <= a + size and a:
                return data[off + addr - a: off + addr - a + n]
        raise KeyError(hex(addr))
    def clean(n):
        # strip LTO/local-rename suffixes so builds can be compared
        return re.sub(r'(\.llvm\.\d+|\.\d+|\.cfi)$', '', n)
    def dump(start, end, tag):
        s, e = syms[start], syms[end]
        for a in range(s, e, 8):
            p, = struct.unpack('<Q', read(a, 8))
            names = sorted(set(clean(n) for n in byaddr.get(p, ['?%x' % p])))
            print(tag, names[0])
    levels = ['__initcall_start', '__initcall0_start', '__initcall1_start', '__initcall2_start', '__initcall3_start',
              '__initcall4_start', '__initcall5_start', '__initcall6_start', '__initcall7_start', '__initcall_end']
    for i in range(len(levels) - 1):
        dump(levels[i], levels[i + 1], levels[i].replace('__initcall', 'L').replace('_start', ''))
    for s, e, t in (('__con_initcall_start', '__con_initcall_end', 'CON'), ('__security_initcall_start', '__security_initcall_end', 'SEC')):
        if s in syms: dump(s, e, t)
main(sys.argv[1])
