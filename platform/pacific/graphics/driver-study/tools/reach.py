import sys,json,pickle,collections,difflib
M=json.load(open(sys.argv[1])); A=pickle.load(open(sys.argv[2],'rb'))['funcs']; B=pickle.load(open(sys.argv[3],'rb'))['funcs']
m={int(a,16):int(b,16) for a,b in M['match'].items()}
ident=set(int(a,16) for a in M['ident']); samemn=set(int(a,16) for a in M['changed_same_mn'])
def reach(F,root):
    seen=set(); st=[root]
    while st:
        f=st.pop()
        if f in seen or f not in F: continue
        seen.add(f); st.extend(F[f]['callees'])
    return seen
byname={f['name']:a for a,f in A.items() if f['name']}
def short(n): 
    import re
    mm=re.match(r'_ZN11qglinternal\d+(vk[A-Za-z0-9]+?)E',n); return mm.group(1) if mm else n
want=sys.argv[4:]
rows=[]
for n,a in sorted(byname.items()):
    s=short(n)
    if not any(s==w or (w.endswith('*') and s.startswith(w[:-1])) for w in want): continue
    r=reach(A,a)
    ch=[f for f in r if f in m and f not in ident and f not in samemn]
    cs=[f for f in r if f in samemn]
    un=[f for f in r if f not in m]
    print('%-34s reach=%3d identical=%3d const-only=%3d changed=%3d unmatched=%d'%(s,len(r),len([f for f in r if f in ident]),len(cs),len(ch),len(un)))
    for f in sorted(ch,key=lambda f:-abs(B[m[f]]['size']-A[f]['size']))[:6]:
        rows.append((f,s))
    print('    changed (old->new size): '+', '.join('%x->%x %d->%d'%(f,m[f],A[f]['size'],B[m[f]]['size']) for f in sorted(ch,key=lambda f:-abs(B[m[f]]['size']-A[f]['size']))[:7]))
