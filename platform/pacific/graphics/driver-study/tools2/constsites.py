# list code sites (addr, function) where selected 32-bit constants are materialised (movz/movk) or internal-id arithmetic happens
import sys,struct
sys.path.insert(0,"work/tools2"); sys.path.insert(0,"work/tools")
import chipids
p=sys.argv[1]; want=[int(x,16) for x in sys.argv[2:]]
b,res,ids,neg,kg,dw=chipids.scan(p)
keys=want or (ids+neg+[v for v in kg if (v>>24)==5]+['sub-0x400000','add+0x400000'])
for v in keys:
    for a,k in res.get(v,[]):
        f=b.func_at(a); print('%-14s @%x in fn %s'%(('%x'%v) if isinstance(v,int) else v,a,('%x'%f) if f else '?'))
