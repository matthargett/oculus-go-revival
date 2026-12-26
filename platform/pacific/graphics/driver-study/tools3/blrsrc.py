# blrsrc.py all.s : for each blr/br reg, walk backwards (linear, max 40 insns, following mov) to the defining instruction; print addr, def
import re,sys,collections
ins=re.compile(r'^\s*([0-9a-f]+):\s+(\S+)\s*(.*)$'); P=[]
for l in open(sys.argv[1]):
    m=ins.match(l)
    if m: P.append((int(m.group(1),16),m.group(2),m.group(3).split('//')[0].split('<')[0].strip()))
H=collections.Counter(); out=[]
for i,(a,op,ar) in enumerate(P):
    if op not in('blr','br'): continue
    r=ar.strip(); d=None
    for j in range(i-1,max(i-60,0),-1):
        a2,op2,ar2=P[j]
        if op2 in('ret',): break
        m=re.match(r'(x\d+)\b',ar2)
        if not m or m.group(1)!=r: 
            if op2=='ldp':
                m3=re.match(r'(x\d+), (x\d+), \[(\w+), #0x([0-9a-f]+)\]',ar2)
                if m3 and r in(m3.group(1),m3.group(2)):
                    o=int(m3.group(4),16)+(8 if r==m3.group(2) else 0); d=('ld',m3.group(3),o,a2); break
            continue
        if op2 in('str','stp','cmp','cbz','cbnz','tst','stur','ccmp','tbz','tbnz','cmn'): continue
        if op2=='mov':
            m2=re.match(r'x\d+, (x\d+)$',ar2)
            if m2: r=m2.group(1); continue
        m2=re.match(r'x\d+, \[(\w+), #0x([0-9a-f]+)\]',ar2)
        if op2=='ldr' and m2: d=('ld',m2.group(1),int(m2.group(2),16),a2); break
        m2=re.match(r'x\d+, \[(\w+)\]',ar2)
        if op2=='ldr' and m2: d=('ld',m2.group(1),0,a2); break
        d=('other',op2+' '+ar2,0,a2); break
    out.append((a,d))
for a,d in out:
    if d and d[0]=='ld': print('%x %s [%s,#0x%x] @%x'%(a,'call',d[1],d[2],d[3]))
    else: print('%x other %s'%(a,d))
