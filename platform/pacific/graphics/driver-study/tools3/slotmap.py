# slotmap.py lib all.s fnstart fnend : symbolically follow adrp/add/ldr/csel/str/stp in the table installer -> slot: (direct GOT import, wrapper)
import sys,re
sys.path.insert(0,'tools2'); sys.path.insert(0,'tools')
import anal2
b=anal2.Bin(sys.argv[1]); lo=int(sys.argv[3],16); hi=int(sys.argv[4],16)
ins=re.compile(r'^\s*([0-9a-f]+):\s+(\S+)\s*(.*)$'); reg={}
out={}
for l in open(sys.argv[2]):
    m=ins.match(l)
    if not m: continue
    a=int(m.group(1),16)
    if a<lo or a>=hi: continue
    op=m.group(2); ar=m.group(3).split('//')[0].split('<')[0].strip()
    if op=='adrp':
        r,v=ar.split(', '); reg[r]=('page',int(v,16))
    elif op=='add':
        m2=re.match(r'(x\d+), (x\d+), #0x([0-9a-f]+)$',ar)
        if m2 and reg.get(m2.group(2),(0,))[0]=='page': reg[m2.group(1)]=('fn',reg[m2.group(2)][1]+int(m2.group(3),16))
        elif m2: reg.pop(m2.group(1),None)
    elif op=='ldr':
        m2=re.match(r'(x\d+), \[(x\d+), #0x([0-9a-f]+)\]$',ar)
        if m2 and reg.get(m2.group(2),(0,))[0]=='page':
            g=reg[m2.group(2)][1]+int(m2.group(3),16); reg[m2.group(1)]=('got',b.gotsym.get(g,'?%x'%g))
        elif m2: reg.pop(m2.group(1),None)
    elif op=='csel':
        d,x,y,c=ar.split(', '); reg[d]=('sel',reg.get(x),reg.get(y),c)
    elif op in('str','stp'):
        m2=re.match(r'(x\d+), \[(x27|x23), #0x([0-9a-f]+)\]$',ar)
        if op=='str' and m2: out[int(m2.group(3),16)]=reg.get(m2.group(1))
        m2=re.match(r'(x\d+), (x\d+), \[(x27|x23), #0x([0-9a-f]+)\]$',ar)
        if op=='stp' and m2:
            o=int(m2.group(4),16); out[o]=reg.get(m2.group(1)); out[o+8]=reg.get(m2.group(2))
for o in sorted(out):
    v=out[o]
    if v and v[0]=='sel':
        def f(x): return x[1] if x and x[0]=='got' else ('fn_%x'%x[1] if x and x[0]=='fn' else str(x))
        print('+0x%x  %s : %s | %s'%(o,v[3],f(v[1]),f(v[2])))
