# gatez.py gate.c delta lo hi : list stores into [lo,hi) (S offsets) with decompiler line number
import re,sys
delta=int(sys.argv[2],0); lo=int(sys.argv[3],0); hi=int(sys.argv[4],0)
for l in open(sys.argv[1]):
    m=re.match(r'^\s*(\d+):\s*\*\((\w+) \*\)\(param_1 \+ (0x[0-9a-f]+|\d+)\) = (.+);$',l.rstrip())
    if not m: continue
    sz=8 if m.group(2) in('undefined8','long','ulong') else 4
    g=int(m.group(3),0)
    for k in range(0,sz,4):
        s=g+k-delta
        if lo<=s<hi: print(m.group(1),hex(s),m.group(4) if sz==4 else m.group(4)+' [8-byte, word %d]'%(k//4))
