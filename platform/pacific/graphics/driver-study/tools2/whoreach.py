# usage: whoreach.py B.pkl addr[,addr...]  -> exported vk entry points whose static call graph reaches addr
import sys,pickle,re,collections
def load(p):
    F=pickle.load(open(p,'rb'))['funcs']
    rev=collections.defaultdict(set)
    for a,f in F.items():
        for c in f['callees']: rev[c].add(a)
    return F,rev
def short(n):
    m=re.match(r'_ZN11qglinternal\d+(vk[A-Za-z0-9]+?)E',n or ''); return m.group(1) if m else None
def who(F,rev,t,limit=4000):
    seen=set(); st=[t]; names=set()
    while st and len(seen)<limit:
        f=st.pop()
        if f in seen: continue
        seen.add(f)
        if f in F and short(F[f]['name']): names.add(short(F[f]['name']))
        st.extend(rev.get(f,()))
    return names
if __name__=='__main__':
    F,rev=load(sys.argv[1])
    for a in sys.argv[2].split(','):
        n=who(F,rev,int(a,16)); print(a,len(n),' '.join(sorted(n))[:600])
