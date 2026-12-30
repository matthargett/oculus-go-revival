import sys,struct
from elftools.elf.elffile import ELFFile
def consts(p):
    e=ELFFile(open(p,'rb')); t=e.get_section_by_name('.text'); code=t.data(); base=t['sh_addr']
    out={}; reg={}
    for i in range(0,len(code)-3,4):
        w=struct.unpack_from('<I',code,i)[0]; op=w&0x7f800000
        if op==0x52800000 and not (w>>31):
            rd=w&31; hw=(w>>21)&3; reg[rd]=((w>>5)&0xffff)<<(16*hw)
            if hw==1: out.setdefault(reg[rd],[]).append(base+i)
        elif op==0x72800000 and not (w>>31):
            rd=w&31; hw=(w>>21)&3
            if rd in reg:
                reg[rd]=(reg[rd]&~(0xffff<<(16*hw)))|(((w>>5)&0xffff)<<(16*hw)); out.setdefault(reg[rd],[]).append(base+i)
        elif (w&0xfc000000) in (0x94000000,0x14000000) or w==0xd65f03c0: reg={}
    for s in e.iter_sections():
        if s.name in('.rodata','.data','.data.rel.ro'):
            d=s.data()
            for i in range(0,len(d)-3,4): out.setdefault(struct.unpack_from('<I',d,i)[0],[]).append(s['sh_addr']+i)
    def isioc(v):
        d=v>>30; size=(v>>16)&0x3fff; typ=(v>>8)&0xff
        return typ==0x09 and size<0x200 and (d!=0 or size==0) and v>0xffff
    return {v:a for v,a in out.items() if isioc(v)}
k={}
for l in open(sys.argv[1]):
    v,n=l.split(); k[int(v,16)]=n
bynr={v&0xff:(v,n) for v,n in k.items()}
for p in sys.argv[2:]:
    c=consts(p); print('==',p.split('/')[-2], len(c),'ioctl words')
    for v in sorted(c,key=lambda v:(v&0xff,v)):
        if v in k: continue
        nr=v&0xff
        if nr in bynr: print('  SIZE/DIR MISMATCH %08x vs kernel %08x %s (user size %d, kernel size %d) sites %s'%(v,bynr[nr][0],bynr[nr][1],(v>>16)&0x3fff,(bynr[nr][0]>>16)&0x3fff,[hex(a) for a in c[v][:3]]))
        else: print('  NOT IN KERNEL TABLE %08x nr 0x%02x sites %s'%(v,nr,[hex(a) for a in c[v][:3]]))
    print('  exact matches:',sum(1 for v in c if v in k))
    sp=[(v,c[v]) for v in c if 0x50<=(v&0xff)<=0x55]
    for v,a in sorted(sp): print('  sparse %08x %s sites %s'%(v,k.get(v,'?'),[hex(x) for x in a]))
