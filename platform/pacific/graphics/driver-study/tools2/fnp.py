# fnp.py <all.s> <start-hex> <end-hex|+len>  print disassembly lines in [start,end)
import sys,re
s=int(sys.argv[2],16); e=sys.argv[3]; e=s+int(e[1:],0) if e.startswith('+') else int(e,16)
pat=re.compile(r'^\s*([0-9a-f]+):\s')
for l in open(sys.argv[1]):
    m=pat.match(l)
    if m:
        a=int(m.group(1),16)
        if s<=a<e: sys.stdout.write(l)
        elif a>=e and a>s: 
            pass
