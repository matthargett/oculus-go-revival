# Stronger chip-id evidence: (1) movz/movk internal ids, (2) 'sub wA,wB,#0x400,lsl#12' followed by cmp/sub small imm on wA, (3) switch range after negative-base add.
import sys,struct,collections,json
sys.path.insert(0,"work/tools2"); sys.path.insert(0,"work/tools")
import anal2,anal
def scan(path):
    b=anal.Bin(path); d=b.data; hits=collections.defaultdict(list)
    for name,sa,sz,off,t in b.secs:
        if name!='.text': continue
        reg={}; based={}   # based[reg]=(addr of sub, ttl)
        for i in range(0,sz-3,4):
            a=sa+i; w=struct.unpack_from('<I',d,off+i)[0]
            op=w&0x7f800000; rd=w&31; rn=(w>>5)&31; hw=(w>>21)&3; imm16=(w>>5)&0xffff
            for r in list(based):
                based[r]=(based[r][0],based[r][1]-1)
                if based[r][1]<=0: del based[r]
            if op==0x52800000: reg[rd]=imm16<<(16*hw); based.pop(rd,None)
            elif op==0x72800000:
                if rd in reg:
                    reg[rd]=(reg[rd]&~(0xffff<<(16*hw))&0xffffffff)|(imm16<<(16*hw)); v=reg[rd]
                    if 0x400100<=v<=0x4003ff: hits[v-0x400000].append((a,'movk'))
                    if 0xffbffc00<=v<=0xffbfff00: hits[((-v)&0xffffffff)-0x400000].append((a,'negbase'))
            elif (w&0x1f800000)==0x11000000 and not (w>>31):   # add/sub(s) imm 32-bit
                sh=(w>>22)&1; im=(w>>10)&0xfff; issub=(w>>30)&1; setf=(w>>29)&1
                if sh and im==0x400 and issub: based[rd if rd!=31 else rn]=(a,40)
                elif not sh and rn in based and issub and 0x100<=im<=0x3ff:
                    hits[im].append((a,'cmp-after-sub' if (setf and rd==31) else 'sub-after-sub'))
                    if not (setf and rd==31): pass
                elif rd in based and rd!=rn: based.pop(rd,None)
                reg.pop(rd,None)
            elif (w&0xfc000000)==0x94000000 or w==0xd65f03c0: reg={}; based={}
    return b,hits
if __name__=='__main__':
    res={}
    for p in sys.argv[1:]:
        try: b,h=scan(p)
        except Exception as e: print('ERR',p,e); continue
        fam=lambda lo,hi: sorted(k for k in h if lo<=k<=hi)
        a5=fam(500,549); a6=fam(600,699); a7=fam(700,799); a4=fam(400,440); a3=fam(300,340)
        def fmt(l): return ' '.join('%d[%s]'%(k,','.join(sorted(set('%x'%a for a,_ in h[k]))[:2])) for k in l)
        print('%-46s A5x: %s | A6x: %s | A7x: %s | A3/4x: %s'%(p.split('/')[-1][:46],fmt(a5) or '-',fmt(a6)[:150] or '-',fmt(a7)[:60] or '-',fmt(a3+a4)[:60] or '-'))
