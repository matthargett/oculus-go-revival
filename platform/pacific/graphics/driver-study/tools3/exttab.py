# exttab.py lib all.s nametab n defs.txt supbase cfg_lo cfg_hi prop_lo prop_hi gatefile
import sys,re,struct
sys.path.insert(0,'tools2'); sys.path.insert(0,'tools')
import anal2
lib,alls,nametab,n,defs,sup,cl,ch,pl,ph=sys.argv[1],sys.argv[2],int(sys.argv[3],0),int(sys.argv[4],0),sys.argv[5],int(sys.argv[6],0),int(sys.argv[7],0),int(sys.argv[8],0),int(sys.argv[9],0),int(sys.argv[10],0)
b=anal2.Bin(lib)
D={}
for l in open(defs):
    k,v=l.split(); D[int(k,0)]=int(v,0) if v!='?' else None
cfgw=set(); propw=set()
ins=re.compile(r'^\s*([0-9a-f]+):\s+(str|stp)\s+(.*)$')
for l in open(alls):
    m=ins.match(l)
    if not m: continue
    a=int(m.group(1),16)
    if not (cl<=a<ch or pl<=a<ph): continue
    mm=re.search(r'\[x\d+, #0x([0-9a-f]+)\]',m.group(3))
    if mm:
        (cfgw if cl<=a<ch else propw).add(int(mm.group(1),16))
gate={}
for l in open(sys.argv[11]):
    p=l.split()
    if len(p)>=2: gate[int(p[0],0)]=p[1]
for i in range(n):
    p=b.relptr.get(nametab+8*i); name=b.cstr(p) if p else '?'
    s=sup+4*i
    print('%2d %-44s S=%#x def=%s hide=%s cls=%s spec=%s gate=%-8s cfg=%s prop=%s'%(i,name,s,D.get(s),D.get(s+4*n),D.get(s+8*n),D.get(s+12*n),gate.get(s,'-'),'y' if s in cfgw else 'n','y' if s in propw else 'n'))
