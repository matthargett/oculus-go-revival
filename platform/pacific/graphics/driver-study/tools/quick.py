import sys,pickle,collections,hashlib
A=pickle.load(open(sys.argv[1],'rb'))['funcs']; B=pickle.load(open(sys.argv[2],'rb'))['funcs']
ha=collections.Counter(f['h'] for f in A.values()); hb=collections.Counter(f['h'] for f in B.values())
print('exact norm-hash common',sum(min(ha[h],hb[h]) for h in ha if h in hb),'of',len(A),len(B))
mh=lambda f: hashlib.sha1(' '.join(f['mn']).encode()).hexdigest()
ma=collections.Counter(mh(f) for f in A.values()); mb=collections.Counter(mh(f) for f in B.values())
print('mnemonic-seq identical',sum(min(ma[h],mb[h]) for h in ma if h in mb))
sa=collections.Counter(f['size'] for f in A.values()); sb=collections.Counter(f['size'] for f in B.values())
print('same size multiset',sum(min(sa[h],sb[h]) for h in sa if h in sb))
