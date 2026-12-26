# argstruct.py all.s callee off : for each "bl callee", find x0 definition (add x0, sp|xN, #imm or mov x0, sp) backwards and stores to [base, #imm+off] / stp covering it; print them
import re,sys
ins=re.compile(r'^\s*([0-9a-f]+):\s+(\S+)\s*(.*)$'); P=[]
for l in open(sys.argv[1]):
    m=ins.match(l)
    if m: P.append((int(m.group(1),16),m.group(2),m.group(3).split('//')[0].split('<')[0].strip()))
callee=int(sys.argv[2],16); fo=int(sys.argv[3],16)
for i,(a,op,ar) in enumerate(P):
    if op!='bl' or int(ar.split()[0],16)!=callee: continue
    base=None
    for j in range(i-1,max(i-40,0),-1):
        a2,op2,ar2=P[j]
        m=re.match(r'x0, (sp|x\d+), #0x([0-9a-f]+)$',ar2)
        if op2=='add' and m: base=(m.group(1),int(m.group(2),16)); break
        if op2=='mov' and ar2 in('x0, sp',): base=('sp',0); break
        m=re.match(r'x0, (x\d+)$',ar2)
        if op2=='mov' and m: base=(m.group(1),0); break
        if op2 in('sub',) and ar2.startswith('x0, x29'): 
            m=re.match(r'x0, x29, #0x([0-9a-f]+)$',ar2); base=('x29',-int(m.group(1),16)); break
    res=[]
    if base:
        tgt=base[1]+fo
        for j in range(i-1,max(i-400,0),-1):
            a2,op2,ar2=P[j]
            if op2=='ret': break
            m=re.match(r'(\w+), \[(\w+), #(-?)0x([0-9a-f]+)\]$',ar2)
            if op2 in('str','stur') and m and m.group(2)==base[0]:
                o=int(m.group(4),16)*(-1 if m.group(3) else 1); sz=8 if m.group(1)[0]=='x' else 4
                if o<=tgt<o+sz: res.append('%x: %s %s'%(a2,op2,ar2))
            m=re.match(r'(\w+), (\w+), \[(\w+), #(-?)0x([0-9a-f]+)\]$',ar2)
            if op2=='stp' and m and m.group(3)==base[0]:
                o=int(m.group(5),16)*(-1 if m.group(4) else 1); sz=8 if m.group(1)[0]=='x' else (16 if m.group(1)[0]=='q' else 4)
                if o<=tgt<o+2*sz: res.append('%x: %s %s'%(a2,op2,ar2))
            if len(res)>=2: break
    print('%x base=%s field@%s : %s'%(a,base,('%s+0x%x'%(base[0],base[1]+fo)) if base else '?',' | '.join(res)))
