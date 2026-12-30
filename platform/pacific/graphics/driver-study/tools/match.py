# Function matcher: exact normalised hash -> dynsym name -> identical mnemonic seq -> order-anchored fuzzy -> global fuzzy (prefiltered)
import sys, pickle, json, collections, difflib, hashlib, bisect, math
A=pickle.load(open(sys.argv[1],'rb')); B=pickle.load(open(sys.argv[2],'rb')); outp=sys.argv[3]
fa=A['funcs']; fb=B['funcs']
m={}; how={}; usedb=set()
def link(a,b,h): m[a]=b; how[a]=h; usedb.add(b)
def group_match(keyf,label):
    ga=collections.defaultdict(list); gb=collections.defaultdict(list)
    for a in sorted(fa):
        if a not in m: ga[keyf(fa[a])].append(a)
    for b in sorted(fb):
        if b not in usedb: gb[keyf(fb[b])].append(b)
    for k,la in ga.items():
        lb=gb.get(k,[])
        if not lb: continue
        if len(la)==1 and len(lb)==1: link(la[0],lb[0],label); continue
        nb={fb[b]['name']:b for b in lb if fb[b]['name']}
        la2=[]
        for a in la:
            n=fa[a]['name']
            if n and n in nb and nb[n] not in usedb: link(a,nb[n],label+'+name')
            else: la2.append(a)
        lb2=[b for b in lb if b not in usedb]
        # ambiguous: pair in address order only when group sizes agree
        if len(la2)==len(lb2):
            for a,b in zip(la2,lb2): link(a,b,label+'+order')
group_match(lambda f:f['h'],'hash')
nb={f['name']:b for b,f in fb.items() if f['name']}
for a,f in sorted(fa.items()):
    if a in m or not f['name']: continue
    b=nb.get(f['name'])
    if b is not None and b not in usedb: link(a,b,'name')
group_match(lambda f:hashlib.sha1(' '.join(f['mn']).encode()).hexdigest(),'mnem')
def feat(x): return set(('S',s) for s in x['strs'])|set(('P',p) for p in x['imps'])
def score(a,b):
    x=fa[a]; y=fb[b]
    sm=difflib.SequenceMatcher(None,x['mn'],y['mn'],autojunk=False); r=sm.ratio()
    fx=feat(x); fy=feat(y)
    j=len(fx&fy)/len(fx|fy) if (fx|fy) else 0.5
    cx=set(m.get(c) for c in x['callees'])-{None}; cy=set(c for c in y['callees'] if c in usedb)
    cj=len(cx&cy)/len(cx|cy) if (cx|cy) else 0.5
    return 0.6*r+0.2*j+0.2*cj, r
# order-anchored
oa=sorted(fa); ob=sorted(fb)
def anchored(thr):
    n=0
    pairs=sorted(m.items())
    # longest increasing subsequence of anchors to be robust to moved functions
    seq=[b for a,b in pairs]; tails=[]; idx=[]; prev=[-1]*len(seq)
    for i,v in enumerate(seq):
        k=bisect.bisect_left(tails,v)
        if k==len(tails): tails.append(v); idx.append(i)
        else: tails[k]=v; idx[k]=i
        prev[i]=idx[k-1] if k else -1
    lis=[]; i=idx[-1]
    while i!=-1: lis.append(pairs[i]); i=prev[i]
    lis.reverse()
    anch=[(0,0)]+lis+[(1<<62,1<<62)]
    for (a0,b0),(a1,b1) in zip(anch,anch[1:]):
        ua=[a for a in oa[bisect.bisect_right(oa,a0):bisect.bisect_left(oa,a1)] if a not in m]
        ub=[b for b in ob[bisect.bisect_right(ob,b0):bisect.bisect_left(ob,b1)] if b not in usedb]
        if not ua or not ub: continue
        c=sorted(((score(a,b),a,b) for a in ua for b in ub),reverse=True)
        for (s,r),a,b in c:
            if s<thr: break
            if a in m or b in usedb: continue
            link(a,b,'anchored s%.2f r%.2f'%(s,r)); n+=1
    return n,len(lis),len(pairs)
for thr in (0.75,0.6,0.5):
    print('anchored thr',thr,anchored(thr))
# global prefiltered
def hist(f):
    c=collections.Counter(f['mn']); n=math.sqrt(sum(v*v for v in c.values())) or 1
    return c,n
ua=[a for a in oa if a not in m]; ub=[b for b in ob if b not in usedb]
Ha={a:hist(fa[a]) for a in ua}; Hb={b:hist(fb[b]) for b in ub}
cands=[]
for a in ua:
    ca,na=Ha[a]; l=[]
    for b in ub:
        cb,nbn=Hb[b]
        cos=sum(v*cb.get(k,0) for k,v in ca.items())/(na*nbn)
        sz=min(len(fa[a]['mn']),len(fb[b]['mn']))/max(len(fa[a]['mn']),len(fb[b]['mn']))
        l.append((cos*sz,b))
    l.sort(reverse=True)
    for _,b in l[:4]:
        s,r=score(a,b); cands.append((s,r,a,b))
cands.sort(reverse=True); n=0
for s,r,a,b in cands:
    if s<0.55: break
    if a in m or b in usedb: continue
    link(a,b,'global s%.2f r%.2f'%(s,r)); n+=1
print('global linked',n)
ua=[a for a in oa if a not in m]; ub=[b for b in ob if b not in usedb]
ident=[a for a in m if fa[a]['h']==fb[m[a]]['h']]
chg=[a for a in m if fa[a]['h']!=fb[m[a]]['h']]
chg_same_mn=[a for a in chg if fa[a]['mn']==fb[m[a]]['mn']]
print('identical',len(ident),'bytes old',sum(fa[a]['size'] for a in ident),'new',sum(fb[m[a]]['size'] for a in ident))
print('changed',len(chg),'bytes old',sum(fa[a]['size'] for a in chg),'new',sum(fb[m[a]]['size'] for a in chg))
print('  of which same mnemonic sequence (operand/constant-only diffs)',len(chg_same_mn),'bytes',sum(fa[a]['size'] for a in chg_same_mn))
print('only old',len(ua),sum(fa[a]['size'] for a in ua)); print('only new',len(ub),sum(fb[b]['size'] for b in ub))
print('how',collections.Counter(h.split(' ')[0] for h in how.values()))
tot=bad=0; badl=[]
for a in ident:
    for x,y in zip(fa[a]['callees'],fb[m[a]]['callees']):
        tot+=1
        if m.get(x)!=y: bad+=1; badl.append((a,x,y))
print('identical-pair callee consistency: edges',tot,'inconsistent',bad)
pairs=sorted(m.items()); print('adjacent order inversions',sum(1 for i in range(1,len(pairs)) if pairs[i][1]<pairs[i-1][1]),'of',len(pairs))
json.dump(dict(match={hex(a):hex(b) for a,b in m.items()},how={hex(a):h for a,h in how.items()},only_old=[hex(a) for a in ua],only_new=[hex(b) for b in ub],
 ident=[hex(a) for a in ident],changed=[hex(a) for a in chg],changed_same_mn=[hex(a) for a in chg_same_mn],bad_edges=[(hex(a),hex(x),hex(y)) for a,x,y in badl]),open(outp,'w'),indent=0)
