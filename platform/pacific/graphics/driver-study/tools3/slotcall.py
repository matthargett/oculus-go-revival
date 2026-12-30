# slotcall.py all.s off[,off..] : find loads of [reg,#off] (ldr/ldp) whose value reaches blr/br within the same function window
import re,sys
L=open(sys.argv[1]).read().split('\n')
offs=[int(x,16) for x in sys.argv[2].split(',')]
ins=re.compile(r'^\s*([0-9a-f]+):\s+(\S+)\s*(.*)$')
P=[]
for l in L:
    m=ins.match(l)
    if m: P.append((int(m.group(1),16),m.group(2),m.group(3).split('//')[0].strip()))
def loads(op,args):
    # returns list of (dstreg, base, off)
    r=[]
    m=re.match(r'(x\d+), \[(x\d+|sp), #0x([0-9a-f]+)\]$',args)
    if op=='ldr' and m: r.append((m.group(1),m.group(2),int(m.group(3),16)))
    m=re.match(r'(x\d+), (x\d+), \[(x\d+|sp), #0x([0-9a-f]+)\]$',args)
    if op=='ldp' and m:
        o=int(m.group(4),16); r.append((m.group(1),m.group(3),o)); r.append((m.group(2),m.group(3),o+8))
    return r
for i,(a,op,args) in enumerate(P):
    for dst,base,o in loads(op,args):
        if o not in offs: continue
        regs={dst}; res=None
        for j in range(i+1,min(i+80,len(P))):
            a2,op2,ar2=P[j]
            if op2 in('blr','br') and ar2.strip() in regs: res=(a2,op2); break
            if op2=='ret': break
            m=re.match(r'(x\d+), (x\d+)$',ar2)
            if op2=='mov' and m and m.group(2) in regs: regs.add(m.group(1)); continue
            d=re.match(r'([xw]\d+)',ar2)
            if d and op2 not in('str','stp','cmp','cbz','cbnz','tst','b','bl','strb','strh','stur','tbz','tbnz','ccmp','cmn') :
                dn='x'+d.group(1)[1:]
                if dn in regs:
                    regs.discard(dn)
                    if not regs: break
            if op2 in('bl','blr'):
                regs={r for r in regs if int(r[1:])>=19}
                if not regs: break
        print('%x load [%s,#0x%x] -> %s'%(a,base,o,('%s at %x'%(res[1],res[0])) if res else 'no indirect call found'))
