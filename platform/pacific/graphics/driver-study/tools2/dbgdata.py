# extract .gnu_debugdata (xz) from an ELF and list function symbols; static only.
import sys,lzma,io
from elftools.elf.elffile import ELFFile
def syms(path):
    e=ELFFile(open(path,'rb')); s=e.get_section_by_name('.gnu_debugdata')
    if s is None: return None
    raw=lzma.decompress(s.data()); e2=ELFFile(io.BytesIO(raw)); st=e2.get_section_by_name('.symtab')
    return sorted((x['st_value'],x['st_size'],x.name,x['st_info']['type']) for x in st.iter_symbols() if x.name)
if __name__=='__main__':
    l=syms(sys.argv[1])
    if l is None: print('no .gnu_debugdata'); sys.exit()
    print(len(l),'symbols',file=sys.stderr)
    for v,sz,n,t in l: print('%x %d %s %s'%(v,sz,t,n))
