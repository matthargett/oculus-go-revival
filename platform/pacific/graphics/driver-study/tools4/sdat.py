# usage: sdat.py transfer.list new.dat.br out.img   (static unpack; brotli stream -> block image)
import sys
try:
    import brotli
except ImportError:
    brotli=None
tl, dat, out = sys.argv[1:4]
lines=open(tl).read().split('\n')
ver=int(lines[0]); total=int(lines[1])
cmds=lines[4:] if ver>=2 else lines[2:]
BS=4096
raw=not dat.endswith('.br')
d=None if raw else brotli.Decompressor()
src=open(dat,'rb')
buf=bytearray()
def read(n):
    global buf
    while len(buf)<n:
        c=src.read(1<<20)
        if not c: break
        buf+=c if raw else d.process(c)
    r=bytes(buf[:n]); del buf[:n]; return r
with open(out,'wb') as o:
    o.truncate(total*BS)
    for l in cmds:
        p=l.split()
        if not p: continue
        if p[0]=='new':
            rs=[int(x) for x in p[1].split(',')]
            for i in range(1,len(rs),2):
                b,e=rs[i],rs[i+1]
                o.seek(b*BS)
                n=(e-b)*BS
                while n:
                    k=min(n,1<<22); x=read(k)
                    if len(x)!=k: raise SystemExit('short data')
                    o.write(x); n-=k
print('ok',total*BS)
