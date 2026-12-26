import sys,os
from elftools.elf.elffile import ELFFile
from elftools.elf.dynamic import DynamicSection
from elftools.elf.gnuversions import GNUVerSymSection, GNUVerNeedSection
def info(p):
    e=ELFFile(open(p,'rb')); needed=[]; soname=None
    for s in e.iter_sections():
        if isinstance(s,DynamicSection):
            for t in s.iter_tags():
                if t.entry.d_tag=='DT_NEEDED': needed.append(t.needed)
                if t.entry.d_tag=='DT_SONAME': soname=t.soname
    ds=e.get_section_by_name('.dynsym'); vs=e.get_section_by_name('.gnu.version'); vn=e.get_section_by_name('.gnu.version_r')
    vmap={}
    if vn:
        for v,auxs in vn.iter_versions():
            for a in auxs: vmap[a['vna_other']]=(v.name,a.name)
    imp=set(); exp=set()
    for i,s in enumerate(ds.iter_symbols()):
        if not s.name: continue
        ver=''
        if vs:
            idx=vs.get_symbol(i)['ndx']
            if isinstance(idx,int) and idx in vmap: ver='@'+vmap[idx][1]
            elif isinstance(idx,str): ver=''
            else:
                try: ver='@'+vmap[int(idx)][1]
                except Exception: ver=''
        (imp if s['st_shndx']=='SHN_UNDEF' else exp).add(s.name+(ver if s['st_shndx']=='SHN_UNDEF' else ''))
    return needed,soname,imp,exp,os.path.getsize(p)
A,B=sys.argv[1],sys.argv[2]
for name in sys.argv[3:]:
    a=info(os.path.join(A,name)); b=info(os.path.join(B,name))
    print('==',name,'size',a[4],'->',b[4],'SONAME',a[1],'->',b[1])
    print('  NEEDED old',a[0]); 
    if a[0]!=b[0]: print('  NEEDED new',b[0])
    print('  imports: %d -> %d  added %s  removed %s'%(len(a[2]),len(b[2]),sorted(b[2]-a[2]),sorted(a[2]-b[2])))
    print('  exports: %d -> %d  added %s  removed %s'%(len(a[3]),len(b[3]),sorted(b[3]-a[3])[:40],sorted(a[3]-b[3])[:40]))
