import sys,os
from elftools.elf.elffile import ELFFile
from elftools.elf.dynamic import DynamicSection
def info(p):
    e=ELFFile(open(p,'rb')); needed=[]; soname=None; tags=set()
    for s in e.iter_sections():
        if isinstance(s,DynamicSection):
            for t in s.iter_tags():
                if t.entry.d_tag=='DT_NEEDED': needed.append(t.needed)
                elif t.entry.d_tag=='DT_SONAME': soname=t.soname
                else: tags.add(str(t.entry.d_tag))
    ds=e.get_section_by_name('.dynsym'); imp=set(); exp=set()
    for s in ds.iter_symbols():
        if not s.name: continue
        (imp if s['st_shndx']=='SHN_UNDEF' else exp).add(s.name)
    secs={s.name:s['sh_type'] for s in e.iter_sections()}
    return needed,soname,imp,exp,tags,secs
a=info(sys.argv[1])
for p in sys.argv[2:]:
    b=info(p)
    print('==',p,'SONAME',b[1])
    print('  NEEDED',b[0], '' if a[0]==b[0] else '  (384: %s)'%a[0])
    print('  imports %d->%d added: %s'%(len(a[2]),len(b[2]),' '.join(sorted(b[2]-a[2]))))
    print('  imports removed: %s'%' '.join(sorted(a[2]-b[2])))
    print('  exports %d->%d added: %s'%(len(a[3]),len(b[3]),' '.join(sorted(x for x in b[3]-a[3]))[:1500]))
    print('  exports removed: %s'%' '.join(sorted(a[3]-b[3]))[:600])
    print('  reloc style:', 'APS2-packed .rela.dyn' if '.relr.dyn' in b[5] or str(b[5].get('.rela.dyn')) not in ('SHT_RELA',) else 'plain RELA', '+RELR' if '.relr.dyn' in b[5] else '', '| .gnu_debugdata' if '.gnu_debugdata' in b[5] else '')
