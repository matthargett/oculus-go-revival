# call-graph propagation: for matched pairs with identical mnemonic sequence, i-th outgoing call must correspond.
import sys,json,pickle,difflib
M=json.load(open(sys.argv[1])); A=pickle.load(open(sys.argv[2],'rb'))['funcs']; B=pickle.load(open(sys.argv[3],'rb'))['funcs']
m={int(a,16):int(b,16) for a,b in M['match'].items()}; used=set(m.values())
changed=True; added=[]; conflicts=[]
while changed:
    changed=False
    for a,b in list(m.items()):
        if A[a]['mn']!=B[b]['mn']: continue
        for x,y in zip(A[a]['callees'],B[b]['callees']):
            if x not in A or y not in B: continue
            if x in m:
                if m[x]!=y: conflicts.append((a,x,m[x],y))
                continue
            if y in used: conflicts.append((a,x,None,y)); continue
            r=difflib.SequenceMatcher(None,A[x]['mn'],B[y]['mn'],autojunk=False).ratio()
            m[x]=y; used.add(y); M['how'][hex(x)]='callgraph r%.2f'%r; added.append((hex(x),hex(y),A[x]['size'],B[y]['size'],round(r,2))); changed=True
print('added',added); print('conflicts',len(set(conflicts)),[(hex(a),hex(x),hex(mx) if mx else None,hex(y)) for a,x,mx,y in sorted(set(conflicts))][:20])
M['match']={hex(a):hex(b) for a,b in m.items()}
M['only_old']=[hex(a) for a in sorted(A) if a not in m]; M['only_new']=[hex(b) for b in sorted(B) if b not in used]
M['ident']=[hex(a) for a in m if A[a]['h']==B[m[a]]['h']]; M['changed']=[hex(a) for a in m if A[a]['h']!=B[m[a]]['h']]
M['changed_same_mn']=[hex(a) for a in m if A[a]['h']!=B[m[a]]['h'] and A[a]['mn']==B[m[a]]['mn']]
json.dump(M,open(sys.argv[1],'w'),indent=0)
S=lambda l,F: sum(F[int(x,16)]['size'] for x in l)
print('identical',len(M['ident']),S(M['ident'],A)); print('changed',len(M['changed']),S(M['changed'],A),S([M['match'][a] for a in M['changed']],B),'same-mnemonics',len(M['changed_same_mn']),S(M['changed_same_mn'],A))
print('only_old',len(M['only_old']),S(M['only_old'],A)); print('only_new',len(M['only_new']),S(M['only_new'],B))
for a in M['only_old']: f=A[int(a,16)]; print(' old-only',a,f['size'],f['name'],sorted(set(f['imps']))[:6],f['strs'][:2])
for b in M['only_new']: f=B[int(b,16)]; print(' new-only',b,f['size'],f['name'],sorted(set(f['imps']))[:6],f['strs'][:2])
