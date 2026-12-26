# Collect ioctl request constants in libgsl: movz/movk-built 32-bit consts and literals with type byte 0x09 (KGSL_IOC_TYPE) and dir bits.
import sys,struct,re
from capstone import Cs, CS_ARCH_ARM64, CS_MODE_ARM
from elftools.elf.elffile import ELFFile
def consts(p):
    e=ELFFile(open(p,'rb')); t=e.get_section_by_name('.text'); code=t.data(); base=t['sh_addr']
    out=set(); reg={}
    for i in range(0,len(code)-3,4):
        w=struct.unpack_from('<I',code,i)[0]
        op=w&0x7f800000
        if op==0x52800000 and not (w>>31):   # movz w
            rd=w&31; hw=(w>>21)&3; reg[rd]=((w>>5)&0xffff)<<(16*hw)
            if hw==1: out.add(reg[rd])
        elif op==0x72800000 and not (w>>31): # movk w
            rd=w&31; hw=(w>>21)&3
            if rd in reg:
                reg[rd]=(reg[rd]&~(0xffff<<(16*hw)))|(((w>>5)&0xffff)<<(16*hw)); out.add(reg[rd])
        elif (w&0xfc000000) in (0x94000000,0x14000000) or w==0xd65f03c0: reg={}
    # also 32-bit words in rodata/data
    for s in e.iter_sections():
        if s.name in('.rodata','.data','.data.rel.ro'):
            d=s.data()
            for i in range(0,len(d)-3,4): out.add(struct.unpack_from('<I',d,i)[0])
    def isioc(v):
        d=v>>30; size=(v>>16)&0x3fff; typ=(v>>8)&0xff
        return typ==0x09 and size<0x200 and (d!=0 or size==0) and v>0xffff
    return {v for v in out if isioc(v)}
a=consts(sys.argv[1]); b=consts(sys.argv[2])
f=lambda s:' '.join('%08x'%v for v in sorted(s,key=lambda v:(v&0xff,v)))
print('old count',len(a),'new count',len(b))
print('common nr set:',' '.join(sorted({'%02x'%(v&0xff) for v in a&b})))
print('only OLD:',f(a-b)); print('only NEW:',f(b-a))
print('all OLD:',f(a))
