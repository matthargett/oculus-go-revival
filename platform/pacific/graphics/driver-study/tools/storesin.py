import sys,re
lst,a,b,lo,hi=sys.argv[1],int(sys.argv[2],16),int(sys.argv[3],16),int(sys.argv[4],16),int(sys.argv[5],16)
R={}; out=[]
for l in open(lst):
    m=re.match(r'\s+([0-9a-f]+):\s+(\S+)\s+(.*)',l)
    if not m: continue
    x=int(m.group(1),16)
    if x<a: continue
    if x>=b: break
    mn,ops=m.group(2),m.group(3)
    mm=re.match(r'[wx](\d+), #0x([0-9a-f]+)',ops)
    if mn=='mov' and mm: R[mm.group(1)]=int(mm.group(2),16); continue
    mm=re.match(r'[wx](\d+), wzr, #0x([0-9a-f]+)',ops)
    if mn=='orr' and mm: R[mm.group(1)]=int(mm.group(2),16); continue
    if mn.startswith('st'):
        mm=re.search(r'\[(x\d+), #0x([0-9a-f]+)\]',ops); off=None
        if mm: base,off=mm.group(1),int(mm.group(2),16)
        else:
            mm=re.search(r'\[(x\d+), x(\d+)\]',ops)
            if mm and mm.group(2) in R: base,off=mm.group(1),R[mm.group(2)]
        if off is not None and lo<=off<hi: out.append('%x:%s %s'%(x,mn,ops.split('//')[0].strip()))
    if mn in('b','ret','br') : out.append('%x:--%s %s'%(x,mn,ops[:12]))
print('\n'.join(out))
