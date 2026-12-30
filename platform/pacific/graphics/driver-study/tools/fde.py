import sys
from elftools.elf.elffile import ELFFile
from elftools.dwarf.callframe import FDE
def fdes(path):
    f=open(path,'rb'); e=ELFFile(f)
    d=e.get_dwarf_info()
    out=[]
    for ent in d.EH_CFI_entries():
        if isinstance(ent,FDE):
            out.append((ent.header['initial_location'], ent.header['address_range']))
    return sorted(set(out)), e
if __name__=='__main__':
    for p in sys.argv[1:]:
        fs,e=fdes(p)
        t=e.get_section_by_name('.text'); ta=t['sh_addr']; ts=t['sh_size']
        cov=0; last=ta; gaps=[]; overl=0
        for a,l in fs:
            if a<ta or a>=ta+ts: continue
            if a<last: overl+=1
            if a>last: gaps.append((last,a-last))
            cov+=l; last=max(last,a+l)
        if last<ta+ts: gaps.append((last,ta+ts-last))
        big=sorted(gaps,key=lambda g:-g[1])[:15]
        print(p, 'nFDE',len(fs),'text',hex(ts),'covered',cov, '%.2f%%'%(100*cov/ts),'overlaps',overl,'ngaps',len(gaps),'gapbytes',sum(g[1] for g in gaps))
        print(' biggest gaps',[(hex(a),l) for a,l in big])
        import collections
        print(' gap size hist',sorted(collections.Counter(min(g[1],64)//4*4 for g in gaps).items()))
