# anal.py with support for Android packed relocations (APS2, DT_ANDROID_RELA) and RELR; same output format.
import sys,struct,pickle
sys.path.insert(0,'work/tools')
import anal
from elftools.elf.elffile import ELFFile
from elftools.dwarf.callframe import FDE
def sleb(d,o):
    r=0;s=0
    while True:
        b=d[o]; o+=1; r|=(b&0x7f)<<s; s+=7
        if not b&0x80:
            if b&0x40: r-=1<<s
            return r,o
def aps2(d):
    assert d[:4]==b'APS2'; o=4
    n,o=sleb(d,o); off,o=sleb(d,o); out=[]; addend=0; info=0
    while len(out)<n:
        gs,o=sleb(d,o); gf,o=sleb(d,o); gd=0
        if gf&2: gd,o=sleb(d,o)
        if gf&1: info,o=sleb(d,o)
        if (gf&8) and (gf&4): x,o=sleb(d,o); addend+=x
        elif not gf&8: addend=0
        for i in range(gs):
            if gf&2: off+=gd
            else: x,o=sleb(d,o); off+=x
            if not gf&1: info,o=sleb(d,o)
            if (gf&8) and not (gf&4): x,o=sleb(d,o); addend+=x
            out.append((off,info&0xffffffffffffffff,addend))
    return out
class Bin(anal.Bin):
    def __init__(s,path):
        s.path=path; s.data=open(path,'rb').read()
        f=open(path,'rb'); e=ELFFile(f); s.elf=e
        s.secs=[(x.name,x['sh_addr'],x['sh_size'],x['sh_offset'],x['sh_type']) for x in e.iter_sections()]
        s.segs=[(p['p_vaddr'],p['p_filesz'],p['p_offset']) for p in e.iter_segments() if p['p_type']=='PT_LOAD']
        d=e.get_dwarf_info(); fs=set()
        for ent in d.EH_CFI_entries():
            if isinstance(ent,FDE): fs.add((ent.header['initial_location'], ent.header['address_range']))
        s.funcs=sorted(x for x in fs if x[1]>0); s.fstarts=[a for a,_ in s.funcs]
        s.names={}; ds=e.get_section_by_name('.dynsym'); s.dynsyms=list(ds.iter_symbols())
        for sym in s.dynsyms:
            if sym['st_shndx']!='SHN_UNDEF' and sym['st_info']['type']=='STT_FUNC': s.names.setdefault(sym['st_value'],sym.name)
        s.plt={}; rp=e.get_section_by_name('.rela.plt'); plt=e.get_section_by_name('.plt')
        if rp is not None and plt is not None:
            for i,r in enumerate(rp.iter_relocations()): s.plt[plt['sh_addr']+0x20+16*i]=s.dynsyms[r['r_info_sym']].name
        s.pltrange=(plt['sh_addr'],plt['sh_addr']+plt['sh_size']) if plt is not None else (0,0)
        s.gotsym={}; s.relptr={}; s.packed=None
        rd=e.get_section_by_name('.rela.dyn')
        if rd is not None:
            raw=rd.data()
            if raw[:4]==b'APS2':
                s.packed='APS2'
                for off,info,add in aps2(raw):
                    t=info&0xffffffff; sym=info>>32
                    if t in (1025,257): s.gotsym[off]=s.dynsyms[sym].name
                    elif t==1027: s.relptr[off]=add
            else:
                for r in rd.iter_relocations():
                    t=r['r_info_type']
                    if t in (1025,257): s.gotsym[r['r_offset']]=s.dynsyms[r['r_info_sym']].name
                    elif t==1027: s.relptr[r['r_offset']]=r['r_addend']
        rr=e.get_section_by_name('.relr.dyn')
        if rr is not None:
            s.packed=(s.packed or '')+'+RELR'; raw=rr.data(); nxt=0
            def add(a):
                o=s.off(a)
                if o is not None: s.relptr[a]=struct.unpack_from('<Q',s.data,o)[0]
            for i in range(0,len(raw),8):
                v=struct.unpack_from('<Q',raw,i)[0]
                if v&1==0: add(v); nxt=v+8
                else:
                    for k in range(63):
                        if (v>>(k+1))&1: add(nxt+8*k)
                    nxt+=63*8
anal.Bin=Bin
analyse=anal.analyse
if __name__=='__main__':
    for p,o in zip(sys.argv[1::2],sys.argv[2::2]):
        b,fs=analyse(p)
        pickle.dump(dict(funcs=fs,plt=b.plt,names=b.names,relptr=b.relptr,secs=b.secs),open(o,'wb'))
        print(p,len(fs),'funcs', sum(1 for f in fs.values() if f['name']),'named','packed=',b.packed,'relptr',len(b.relptr),'gotsym',len(b.gotsym))
