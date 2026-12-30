# SPDX-License-Identifier: Apache-2.0
# Read the "super" partition layout of an Android GPT disk image, list its logical partitions
# and copy one out. usage: lp.py <disk image> <partition name> <output file>
import sys, struct
img, want, out = sys.argv[1], sys.argv[2], sys.argv[3]
f = open(img, 'rb')
f.seek(512); h = f.read(92)
lba, = struct.unpack_from('<Q', h, 72); n, sz = struct.unpack_from('<II', h, 80)
f.seek(lba * 512); base = None
for _ in range(n):
    e = f.read(sz)
    if e[56:128].decode('utf-16le').rstrip('\0') == 'super':
        base = struct.unpack_from('<Q', e, 32)[0] * 512
assert base is not None
f.seek(base + 12288); m = f.read(256)
assert m[:4] == b'0PLA', m[:4]
hsize, = struct.unpack_from('<I', m, 8)
tsize, = struct.unpack_from('<I', m, 44)
p_off, p_n, p_sz, e_off, e_n, e_sz = struct.unpack_from('<IIIIII', m, 80)
f.seek(base + 12288 + hsize); t = f.read(tsize)
for i in range(p_n):
    p = t[p_off + i * p_sz: p_off + (i + 1) * p_sz]
    name = p[:36].rstrip(b'\0').decode(); attr, first, count, group = struct.unpack_from('<IIII', p, 36)
    ext = [struct.unpack_from('<QIQI', t, e_off + (first + j) * e_sz) for j in range(count)]
    print(name, sum(x[0] for x in ext) * 512, ext[:3])
    if name == want:
        with open(out, 'wb') as o:
            for sectors, kind, data, src in ext:
                assert kind == 0
                f.seek(base + data * 512); left = sectors * 512
                while left:
                    b = f.read(min(left, 1 << 24)); o.write(b); left -= len(b)
