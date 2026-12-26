import sys
sys.path.insert(0,"work/tools2"); sys.path.insert(0,"work/tools")
import chipids
for p in sys.argv[1:]:
    b,res,ids,neg,kg,dw=chipids.scan(p)
    vs=sorted(v for v in res if isinstance(v,int) and (v>>12)==0x401 )
    print(p.split('/')[-2]+'/'+p.split('/')[-1], ' '.join('1.1.%d(0x%x)x%d@%s'%(v&0xfff,v,len(res[v]),','.join('%x'%a for a,_ in res[v][:3])) for v in vs))
