# Static per-function feature extraction for AArch64 ELF .so (no execution of target)
import sys, struct, hashlib, pickle, bisect
from elftools.elf.elffile import ELFFile
from elftools.dwarf.callframe import FDE
from capstone import Cs, CS_ARCH_ARM64, CS_MODE_ARM
from capstone.arm64 import ARM64_OP_REG

class Bin:
    def __init__(s, path):
        s.path=path
        s.data=open(path,'rb').read()
        f=open(path,'rb'); e=ELFFile(f); s.elf=e
        s.secs=[(x.name,x['sh_addr'],x['sh_size'],x['sh_offset'],x['sh_type']) for x in e.iter_sections()]
        s.segs=[(p['p_vaddr'],p['p_filesz'],p['p_offset']) for p in e.iter_segments() if p['p_type']=='PT_LOAD']
        # FDEs
        d=e.get_dwarf_info(); fs=set()
        for ent in d.EH_CFI_entries():
            if isinstance(ent,FDE): fs.add((ent.header['initial_location'], ent.header['address_range']))
        s.funcs=sorted(fs); s.fstarts=[a for a,_ in s.funcs]
        # dynsym
        s.names={}; s.imports=[]
        ds=e.get_section_by_name('.dynsym')
        s.dynsyms=list(ds.iter_symbols())
        for sym in s.dynsyms:
            if sym['st_shndx']!='SHN_UNDEF' and sym['st_info']['type']=='STT_FUNC': s.names.setdefault(sym['st_value'],sym.name)
        # plt
        s.plt={}
        rp=e.get_section_by_name('.rela.plt'); plt=e.get_section_by_name('.plt')
        if rp is not None and plt is not None:
            for i,r in enumerate(rp.iter_relocations()):
                s.plt[plt['sh_addr']+0x20+16*i]=s.dynsyms[r['r_info_sym']].name
        s.pltrange=(plt['sh_addr'],plt['sh_addr']+plt['sh_size']) if plt is not None else (0,0)
        # got globals and relative relocs
        s.gotsym={}; s.relptr={}
        rd=e.get_section_by_name('.rela.dyn')
        if rd is not None:
            for r in rd.iter_relocations():
                t=r['r_info_type']
                if t in (1025,257):  # GLOB_DAT, ABS64
                    s.gotsym[r['r_offset']]=s.dynsyms[r['r_info_sym']].name
                elif t==1027: s.relptr[r['r_offset']]=r['r_addend']
    def sec_of(s,a):
        for n,sa,sz,off,t in s.secs:
            if sa and sa<=a<sa+sz: return n
        return None
    def off(s,a):
        for va,fsz,o in s.segs:
            if va<=a<va+fsz: return a-va+o
        return None
    def cstr(s,a,maxlen=200):
        o=s.off(a)
        if o is None: return None
        end=s.data.find(b'\0',o,o+maxlen)
        if end<0 or end==o: return None
        b=s.data[o:end]
        if len(b)<3: return None
        if all(32<=c<127 or c in (9,10,13) for c in b): return b.decode()
        return None
    def func_at(s,a):
        i=bisect.bisect_right(s.fstarts,a)-1
        if i>=0 and s.funcs[i][0]<=a<s.funcs[i][0]+s.funcs[i][1]: return s.funcs[i][0]
        return None

def analyse(path):
    b=Bin(path)
    md=Cs(CS_ARCH_ARM64,CS_MODE_ARM); md.detail=True
    out={}
    for fa,fl in b.funcs:
        o=b.off(fa); code=b.data[o:o+fl]
        norm=[]; mn=[]; strs=[]; imps=[]; callees=[]; drefs=[]; consts=[]; tails=[]
        page={}  # reg -> adrp page
        addr=fa; n_ins=0
        insns=list(md.disasm(code,fa))
        dec={i.address:i for i in insns}
        for k in range(0,fl-3,4):
            a=fa+k; w=struct.unpack_from('<I',code,k)[0]; ins=dec.get(a)
            m=ins.mnemonic if ins else '.word'
            tok=None; nw=w
            if (w&0x9f000000)==0x90000000:   # adrp
                immlo=(w>>29)&3; immhi=(w>>5)&0x7ffff; imm=(immhi<<2)|immlo
                if imm&(1<<20): imm-=1<<21
                page[w&31]=((a>>12)+imm)<<12; nw=w&0x9f00001f
            elif (w&0x9f000000)==0x10000000: # adr
                immlo=(w>>29)&3; immhi=(w>>5)&0x7ffff; imm=(immhi<<2)|immlo
                if imm&(1<<20): imm-=1<<21
                t=a+imm; nw=w&0x9f00001f
                st=b.cstr(t); tok=('S',st) if st else ('D',b.sec_of(t))
                if st: strs.append(st)
            elif (w&0x7c000000)==0x14000000: # b/bl
                imm=w&0x3ffffff
                if imm&(1<<25): imm-=1<<26
                t=a+imm*4
                if fa<=t<fa+fl and not (w>>31): pass
                else:
                    nw=w&0xfc000000
                    if t in b.plt: tok=('P',b.plt[t]); imps.append(b.plt[t])
                    else:
                        tok=('F',); (callees if (w>>31) else tails).append(t)
                        if not (w>>31): callees.append(t)
            elif (w&0x3b000000)==0x18000000: # ldr literal
                nw=w&0xff00001f
            elif (w&0x7f800000)==0x11000000 and ((w>>5)&31) in page:  # add imm
                rn=(w>>5)&31; t=page[rn]+((w>>10)&0xfff); nw=w&~(0xfff<<10)
                st=b.cstr(t) if b.sec_of(t)=='.rodata' else None
                if st: tok=('S',st); strs.append(st)
                else: tok=('D',b.sec_of(t)); drefs.append(t)
            elif (w&0x3b000000)==0x39000000 and ((w>>5)&31) in page:  # ldr/str uimm12
                rn=(w>>5)&31; size=(w>>30)&3
                if (w>>26)&1 and (w>>23)&1: size=4
                t=page[rn]+(((w>>10)&0xfff)<<size); nw=w&~(0xfff<<10)
                if t in b.gotsym: tok=('G',b.gotsym[t])
                else: tok=('D',b.sec_of(t))
                drefs.append(t)
            elif (w&0x7f800000)==0x52800000 or (w&0x7f800000)==0x72800000 or (w&0x7f800000)==0x12800000: # movz/movk/movn
                consts.append((w>>5)&0xffff)
            # update page tracking: drop regs written (other than adrp itself)
            if ins is not None and (w&0x9f000000)!=0x90000000 and page:
                try:
                    _,wr=ins.regs_access()
                    for r in wr:
                        nm=ins.reg_name(r)
                        if nm and nm[0] in 'xw' and nm[1:].isdigit(): page.pop(int(nm[1:]),None)
                except Exception: pass
            if m in ('bl','blr','ret','br'): 
                if m in ('bl','blr'):  # caller-saved clobber
                    for r in list(page):
                        if r<19: page.pop(r)
            norm.append(struct.pack('<I',nw)); 
            if tok: norm.append(repr(tok).encode())
            mn.append(m)
        h=hashlib.sha1(b''.join(norm)).hexdigest()
        out[fa]=dict(addr=fa,size=fl,h=h,mn=mn,strs=strs,imps=imps,callees=callees,tails=tails,drefs=drefs,consts=consts,name=b.names.get(fa),raw=hashlib.sha1(code).hexdigest())
    return b,out
if __name__=='__main__':
    for p,o in zip(sys.argv[1::2],sys.argv[2::2]):
        b,fs=analyse(p)
        pickle.dump(dict(funcs=fs,plt=b.plt,names=b.names,relptr=b.relptr,secs=b.secs),open(o,'wb'))
        print(p,len(fs),'funcs', sum(1 for f in fs.values() if f['name']),'named')
