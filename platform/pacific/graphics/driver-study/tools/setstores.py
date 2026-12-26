# list instructions that store to [reg, #imm] with imm in a range, grouped by function
import sys,re,pickle,bisect,collections
lst,pkl,lo,hi=sys.argv[1],sys.argv[2],int(sys.argv[3],16),int(sys.argv[4],16)
F=pickle.load(open(pkl,'rb'))['funcs']; st=sorted(F)
c=collections.defaultdict(list)
for l in open(lst):
    m=re.match(r'\s+([0-9a-f]+):\s+(st[a-z]*|ld[a-z]*|add)\s+(.*)',l)
    if not m: continue
    mm=re.search(r'#0x([0-9a-f]+)\]?$',m.group(3))
    if not mm: continue
    imm=int(mm.group(1),16)
    if lo<=imm<hi:
        a=int(m.group(1),16); f=st[bisect.bisect_right(st,a)-1]
        c[(f,m.group(2)[:2])].append((a,imm))
for (f,k),v in sorted(c.items()):
    print(hex(f),F[f]['size'],k,len(v),' '.join('%x:+%x'%x for x in v[:14]))
