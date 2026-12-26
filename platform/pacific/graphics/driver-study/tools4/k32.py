# k32.py listing.s hexconst... : find sites where a 32-bit constant is materialised by mov/movk (or mov+movk pairs)
import re,sys
want=set(int(x,16) for x in sys.argv[2:])
reg={}
for l in open(sys.argv[1]):
    m=re.match(r'^\s*([0-9a-f]+):\s+(\S+)\s*(.*)$',l)
    if not m: continue
    a=int(m.group(1),16); op=m.group(2); ar=m.group(3).split('//')[0].strip()
    if op in ('ret','b','br'): reg={}
    mm=re.match(r'([wx]\d+), #(-?0x[0-9a-f]+|-?\d+)(?:, lsl #(\d+))?$',ar)
    if op=='mov' and mm:
        v=(int(mm.group(2),0)<<int(mm.group(3) or 0))&0xffffffffffffffff; reg[mm.group(1)[1:]]=v
        if v&0xffffffff in want: print('%x mov %s = %08x'%(a,mm.group(1),v&0xffffffff))
    elif op=='movk' and mm:
        r=mm.group(1)[1:]; sh=int(mm.group(3) or 0); v=reg.get(r,0); v=(v&~(0xffff<<sh))|(int(mm.group(2),0)<<sh); reg[r]=v
        if v&0xffffffff in want: print('%x movk %s = %08x'%(a,mm.group(1),v&0xffffffff))
    else:
        mm=re.match(r'([wx]\d+), wzr, #(0x[0-9a-f]+)$',ar)
        if op=='orr' and mm:
            reg[mm.group(1)[1:]]=int(mm.group(2),16)
            if int(mm.group(2),16) in want: print('%x orr %s = %08x'%(a,mm.group(1),int(mm.group(2),16)))
