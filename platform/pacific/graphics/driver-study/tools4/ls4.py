# list CP_LOAD_STATE4 (pkt7 0x70b0xxxx) header sites and nearby 32-bit constants built by mov/movk/orr-imm
import re,sys
sys.path.insert(0,'tools2'); sys.path.insert(0,'tools')
import anal2
lib,lst=sys.argv[1:3]
b=anal2.Bin(lib)
L=[]
for l in open(lst):
    m=re.match(r'^\s*([0-9a-f]+):\s+(\S+)\s*(.*)$',l)
    if m: L.append((int(m.group(1),16),m.group(2),m.group(3).split('//')[0].strip()))
def consts(i0,i1):
    reg={}; out=[]
    for a,op,ar in L[i0:i1]:
        m=re.match(r'(w\d+), #0x([0-9a-f]+)(?:, lsl #(\d+))?$',ar)
        if op=='mov' and m: reg[m.group(1)]=int(m.group(2),16)<<int(m.group(3) or 0); out.append((a,m.group(1),reg[m.group(1)]))
        elif op=='movk' and m:
            sh=int(m.group(3) or 0); v=reg.get(m.group(1),0); v=(v&~(0xffff<<sh))|(int(m.group(2),16)<<sh); reg[m.group(1)]=v; out.append((a,m.group(1),v))
        m=re.match(r'(w\d+), wzr, #0x([0-9a-f]+)$',ar)
        if op=='orr' and m: reg[m.group(1)]=int(m.group(2),16); out.append((a,m.group(1),reg[m.group(1)]))
    return out
for i,(a,op,ar) in enumerate(L):
    if op=='movk' and '#0x70b0, lsl #16' in ar:
        cs=consts(max(0,i-14),i+14)
        fn=b.func_at(a)
        vals=sorted(set(v for _,_,v in cs if v>0xffff))
        print('%x fn %x :'%(a,fn or 0),' '.join('%08x'%v for v in vals))
