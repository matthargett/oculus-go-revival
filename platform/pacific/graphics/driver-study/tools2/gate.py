# locate the A5x chip gate (cmp against 0x40021c + switch on id-0x4001f8) and other A5x id sites; print function addresses
import sys,struct
sys.path.insert(0,"work/tools2"); sys.path.insert(0,"work/tools")
import chipids2,anal
from capstone import Cs, CS_ARCH_ARM64, CS_MODE_ARM
md=Cs(CS_ARCH_ARM64,CS_MODE_ARM)
for p in sys.argv[1:]:
    b,h=chipids2.scan(p)
    print('==',p)
    for k in sorted(h):
        if 500<=k<=549:
            print('   id %d: '%k+', '.join('%x(%s) in fn %x'%(a,kind,b.func_at(a) or 0) for a,kind in h[k]))
    for a,kind in h.get(540,[]):
        f=b.func_at(a); o=b.off(a)
        # show the compare that consumes it and the switch bound
        txt=[]
        for ins in md.disasm(b.data[o-8:o+0x60],a-8):
            if ins.mnemonic in('cmp','b.ne','b.eq','b.hi','movk','mov','add','sub','br') : txt.append('%x %s %s'%(ins.address,ins.mnemonic,ins.op_str))
        print('   gate fn %x: '%f+' | '.join(txt[:14]))
