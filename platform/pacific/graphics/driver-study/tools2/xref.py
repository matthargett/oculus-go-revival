# find code xrefs (adrp+add / adrp+ldr / adr) to an address range, and data (relative reloc) pointers into it
import sys,struct
sys.path.insert(0,"work/tools2"); sys.path.insert(0,"work/tools")
import anal2,anal
def xrefs(b,lo,hi):
    d=b.data; out=[]
    for name,sa,sz,off,t in b.secs:
        if name!='.text': continue
        page={}
        for i in range(0,sz-3,4):
            a=sa+i; w=struct.unpack_from('<I',d,off+i)[0]
            if (w&0x9f000000)==0x90000000:
                immlo=(w>>29)&3; immhi=(w>>5)&0x7ffff; imm=(immhi<<2)|immlo
                if imm&(1<<20): imm-=1<<21
                page[w&31]=((a>>12)+imm)<<12; continue
            if (w&0x9f000000)==0x10000000:
                immlo=(w>>29)&3; immhi=(w>>5)&0x7ffff; imm=(immhi<<2)|immlo
                if imm&(1<<20): imm-=1<<21
                t2=a+imm
                if lo<=t2<hi: out.append((a,t2,'adr'))
            elif (w&0x7f800000)==0x11000000 and ((w>>5)&31) in page and (w>>31):
                t2=page[(w>>5)&31]+((w>>10)&0xfff)
                if lo<=t2<hi: out.append((a,t2,'add'))
            elif (w&0x3b000000)==0x39000000 and ((w>>5)&31) in page:
                size=(w>>30)&3; t2=page[(w>>5)&31]+(((w>>10)&0xfff)<<size)
                if lo<=t2<hi: out.append((a,t2,'mem'))
            if (w&0xfc000000)==0x94000000 or w==0xd65f03c0: page={}
    return out
if __name__=='__main__':
    b=anal.Bin(sys.argv[1]); lo=int(sys.argv[2],16); hi=int(sys.argv[3],16) if len(sys.argv)>3 else lo+8
    for a,t,k in xrefs(b,lo,hi): print('code %x -> %x (%s) fn %x'%(a,t,k,b.func_at(a) or 0))
    for o,ad in sorted(b.relptr.items()):
        if lo<=ad<hi: print('data ptr @%x -> %x'%(o,ad))
