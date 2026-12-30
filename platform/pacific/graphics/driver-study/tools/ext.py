import sys,struct,pickle,re
sys.path.insert(0,'work/tools')
import anal
path=sys.argv[1]; b=anal.Bin(path); d=b.data
names=sorted(set(re.findall(rb'VK_[A-Z]+_[a-z0-9_]+\x00',d)))
rev={}
for off,add in b.relptr.items(): rev.setdefault(add,[]).append(off)
print(path,'ext-name strings',len(names))
rows=[]
for n in names:
    for m in re.finditer(re.escape(n),d):
        o=m.start()
        if o and d[o-1]!=0: continue
        # file offset -> vaddr (identity in first/second LOAD here; data seg: check)
        va=None
        for v,fsz,fo in b.segs:
            if fo<=o<fo+fsz: va=o-fo+v
        rows.append((va,n[:-1].decode(),b.sec_of(va),[hex(x) for x in rev.get(va,[])]))
for r in sorted(rows): print(' %x %-52s %s ptr-relocs@%s'%r)
