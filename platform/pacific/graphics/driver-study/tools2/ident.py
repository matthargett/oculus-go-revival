# Static identification of an Adreno blob. Never loads/executes it.
import sys,re,os,hashlib,json,struct
from elftools.elf.elffile import ELFFile
from elftools.elf.dynamic import DynamicSection
def ident(p):
    d=open(p,'rb').read(); r=dict(file=os.path.basename(p),size=len(d),sha256=hashlib.sha256(d).hexdigest())
    try:
        e=ELFFile(open(p,'rb'))
    except Exception as ex:
        r['err']=str(ex); return r
    r['bits']=e.elfclass; r['machine']=e['e_machine']
    for s in e.iter_sections():
        if s.name=='.note.gnu.build-id':
            for n in s.iter_notes(): r['buildid']=n['n_desc']
        if isinstance(s,DynamicSection):
            r['needed']=[t.needed for t in s.iter_tags() if t.entry.d_tag=='DT_NEEDED']
            so=[t.soname for t in s.iter_tags() if t.entry.d_tag=='DT_SONAME']; r['soname']=so[0] if so else None
    m=re.search(rb'Driver Build: ([^\n\0]*)\nDate: ([^\n\0]*)\nCompiler Version: ([^\n\0]*)\n(?:Driver Branch: ([^\n\0]*))?',d)
    if m: r['build']=m.group(1).decode(); r['date']=m.group(2).decode(); r['compiler']=m.group(3).decode(); r['branch']=(m.group(4) or b'').decode()
    m=re.search(rb'V@(\d+\.\d+)[^\0]{0,120}',d); 
    if m: r['vstr']=m.group(0).decode(errors='replace')
    # standalone version literals like "415.0"
    vs=sorted(set(x.decode() for x in re.findall(rb'\x00(\d{3,4}\.\d)\x00',d)))
    r['verlit']=vs
    r['names']=sorted(set(x.decode() for x in re.findall(rb'Adreno \(TM\) [0-9A-Za-z]+',d)))
    r['nfwrite']=None
    return r
if __name__=='__main__':
    out=[]
    for p in sys.argv[2:]:
        r=ident(p); out.append(r)
        print('%-44s %8d %s b%s bid=%s ver=%s build=%s date=%s cc=%s names=%d[%s]'%(r['file'][:44],r['size'],r['sha256'][:12],r.get('bits'),(r.get('buildid') or '')[:16],','.join(r.get('verlit',[])),r.get('build'),r.get('date'),r.get('compiler'),len(r.get('names',[])),' '.join(n.replace('Adreno (TM) ','') for n in r.get('names',[]))[:90]))
    json.dump(out,open(sys.argv[1],'w'),indent=1)
