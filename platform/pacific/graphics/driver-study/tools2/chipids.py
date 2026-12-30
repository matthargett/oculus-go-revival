# Find internal Adreno chip-id constants (0x400000+model, e.g. 0x40021c=540, 0x400212=530) and KGSL chip ids (0x05MMmmpp) in code and data.
import sys,struct,bisect,collections
sys.path.insert(0,"work/tools2"); sys.path.insert(0,"work/tools")
import anal2 as _a2; import anal
def scan(path,verbose=True):
    b=anal.Bin(path); d=b.data
    res=collections.defaultdict(list)   # value -> [(addr,kind)]
    for name,sa,sz,off,t in b.secs:
        if name!='.text': continue
        reg={}
        for i in range(0,sz-3,4):
            a=sa+i; w=struct.unpack_from('<I',d,off+i)[0]
            op=w&0x7f800000; rd=w&31; hw=(w>>21)&3; imm=(w>>5)&0xffff
            if op==0x52800000: reg[rd]=(imm<<(16*hw),a)                       # movz
            elif op==0x12800000: reg[rd]=((~(imm<<(16*hw)))&0xffffffff,a)     # movn
            elif op==0x72800000:                                               # movk
                if rd in reg:
                    v=(reg[rd][0]&~(0xffff<<(16*hw))&0xffffffff)|(imm<<(16*hw)); reg[rd]=(v,reg[rd][1])
                    res[v].append((a,'mov'))
            elif (w&0x7f000000)==0x32000000 and ((w>>5)&31)==31:               # orr wd, wzr, #bitmask  (not decoded; ignore)
                reg.pop(rd,None)
            elif (w&0xfc000000) in (0x94000000,) or w==0xd65f03c0: reg={}
            elif (w&0x7f800000)==0x11000000 or (w&0x7f800000)==0x51000000 or (w&0x7f800000)==0x71000000 or (w&0x7f800000)==0x31000000:
                # add/sub/subs/adds imm with lsl #12 :  sub wX, wY, #0x400, lsl #12
                sh=(w>>22)&1; im=(w>>10)&0xfff
                if sh and im==0x400: res[('sub-0x400000' if (w>>30)&1 else 'add+0x400000')].append((a,'addsub'))
    def isint(v): return isinstance(v,int)
    ids=sorted(v for v in res if isint(v) and 0x400100<=v<=0x4003ff)
    neg=sorted(v for v in res if isint(v) and 0xffbffc00<=v<=0xffbfff00)
    kg=sorted(v for v in res if isint(v) and (v>>24) in (5,6,7) and ((v>>16)&0xff)<0x60 and (v&0xffff)<0x200 and (v>>8)&0xff<0x40 and v>=0x05000000)
    # data words
    dw=collections.defaultdict(list)
    for name,sa,sz,off,t in b.secs:
        if name in ('.rodata','.data','.data.rel.ro') and t!='SHT_NOBITS':
            for i in range(0,sz-3,4):
                v=struct.unpack_from('<I',d,off+i)[0]
                if 0x400100<=v<=0x4003ff or (0x05000000<=v<=0x0500ffff+0x90000 and (v&0xff00)==0) : dw[v].append(sa+i)
    return b,res,ids,neg,kg,dw
if __name__=='__main__':
    for p in sys.argv[1:]:
        b,res,ids,neg,kg,dw=scan(p)
        print('==',p)
        print(' code internal ids:',' '.join('%x(%d)x%d'%(v,v-0x400000,len(res[v])) for v in ids))
        print(' code negated bases:',' '.join('-%x(%d)x%d'%((-v)&0xffffffff,((-v)&0xffffffff)-0x400000,len(res[v])) for v in neg))
        print(' code sub #0x400,lsl12:',len(res.get('sub-0x400000',[])),'add:',len(res.get('add+0x400000',[])))
        print(' code kgsl-like ids:',' '.join('%08x'%v for v in kg)[:400])
        di=sorted(v for v in dw if v<0x1000000); dk=sorted(v for v in dw if v>=0x1000000)
        print(' data internal ids:',' '.join('%x(%d)@%x'%(v,v-0x400000,dw[v][0]) for v in di)[:900])
        print(' data kgsl ids:',' '.join('%08x@%x'%(v,dw[v][0]) for v in dk)[:900])
