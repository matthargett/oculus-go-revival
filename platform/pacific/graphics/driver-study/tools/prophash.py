import sys,struct,pickle,itertools
sys.path.insert(0,'work/tools')
from qglhash import qglhash
rotl=lambda h,n:((h<<n)|(h>>(32-n)))&0xffffffff
rotr=lambda h,n:((h>>n)|(h<<(32-n)))&0xffffffff
def back(h,suffix):
    for c in reversed(suffix.lower().encode()): h=rotr(h^c,5)
    return h
lib,tbl,dsp,ext,base=sys.argv[1],int(sys.argv[2],16),sys.argv[3],sys.argv[4],int(sys.argv[5],16)
d=open(lib,'rb').read(); ds=pickle.load(open(dsp,'rb')); tab=pickle.load(open(ext,'rb'))
pre={}
for i,o,name in tab:
    f=base+4*i
    if f not in ds: continue
    h=struct.unpack_from('<I',d,tbl+ds[f][0]-4)[0]
    p=back(h,name); pre.setdefault(p,[]).append(name)
    if i<4: print(name,'entry hash %08x'%h,'cfg-key hash %08x'%qglhash(name),'prefix-hash %08x'%p)
print({('%08x'%k):len(v) for k,v in pre.items()})
