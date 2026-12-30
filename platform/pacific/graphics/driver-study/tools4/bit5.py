# bit5.py listing.s off bit : sites that load a 32-bit word from [x, #off] and test/extract the given bit within 8 insns
import re,sys
off=int(sys.argv[2],16); bit=int(sys.argv[3])
L=[]
for l in open(sys.argv[1]):
    m=re.match(r'^\s*([0-9a-f]+):\s+(.*)$',l)
    if m: L.append((int(m.group(1),16),re.sub(r'\s+',' ',m.group(2).split('//')[0].strip())))
pat=re.compile(r'ldr w(\d+), \[x(\d+), #0x%x\]$'%off)
for i,(a,t) in enumerate(L):
    m=pat.match(t)
    if not m: continue
    r=m.group(1)
    for j in range(i+1,min(len(L),i+9)):
        u=L[j][1]
        if re.match(r'(tbz|tbnz) w%s, #0x%x,'%(r,bit),u) or re.match(r'ubfx [wx]\d+, [wx]%s, #%d, #1$'%(r,bit),u) or re.match(r'(and|tst) (w\d+, )?w%s, #0x%x$'%(r,1<<bit),u) or re.match(r'lsr w\d+, w%s, #%d$'%(r,bit),u):
            print('%x: %s   -> %x: %s'%(a,t,L[j][0],u)); break
        if re.match(r'(ldr|ldp|mov|add|sub|and|orr|ldrb|ldrh|ldur|csel|cset|bl|blr) [wx]%s\b'%r,u) or u.startswith('bl ') or u.startswith('blr') or u=='ret': break
