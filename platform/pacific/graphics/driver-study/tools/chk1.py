import sys,pickle
sys.path.insert(0,'work/tools')
import anal
for p in sys.argv[1:]:
    b=anal.Bin(p)
    fn=[s for s in b.dynsyms if s['st_shndx']!='SHN_UNDEF' and s['st_info']['type']=='STT_FUNC']
    addrs=set(s['st_value'] for s in fn)
    st=set(b.fstarts)
    print(p,'dyn funcs',len(fn),'distinct addr',len(addrs),'at FDE start',len(addrs&st),'inside FDE not start',sum(1 for a in addrs-st if b.func_at(a)), 'undef',sum(1 for s in b.dynsyms if s['st_shndx']=='SHN_UNDEF'), 'objs',[(s.name,hex(s['st_value']),s['st_size']) for s in b.dynsyms if s['st_shndx']!='SHN_UNDEF' and s['st_info']['type']!='STT_FUNC'][:10])
    na=[s for s in fn if s['st_value'] not in st][:8]
    print([(s.name[:60],hex(s['st_value']),s['st_size'],hex(b.func_at(s['st_value']) or 0)) for s in na])
