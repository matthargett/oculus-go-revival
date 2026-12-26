import sys,json,pickle,collections
M=json.load(open(sys.argv[1])); A=pickle.load(open(sys.argv[2],'rb'))['funcs']; B=pickle.load(open(sys.argv[3],'rb'))['funcs']
m={int(a,16):int(b,16) for a,b in M['match'].items()}
rows=[]
for a,b in m.items():
    x=A[a]; y=B[b]
    if x['h']==y['h']: continue
    ca=collections.Counter(x['mn']); cb=collections.Counter(y['mn'])
    d={k:cb[k]-ca[k] for k in set(ca)|set(cb) if cb[k]!=ca[k]}
    cond=sum(v for k,v in d.items() if k in('cbz','cbnz','tbz','tbnz') or k.startswith('b.'))
    rows.append((y['size']-x['size'],a,b,x,y,cond,d))
rows.sort(key=lambda r:-abs(r[0]))
out=open(sys.argv[4],'w')
for dl,a,b,x,y,cond,d in rows:
    ia=collections.Counter(x['imps']); ib=collections.Counter(y['imps'])
    imp=['%+d %s'%(ib[k]-ia[k],k) for k in sorted(set(ia)|set(ib)) if ib[k]!=ia[k]]
    sa=set(x['strs']); sb=set(y['strs'])
    line='%x->%x size %d->%d (%+d) condbr %+d calls %d->%d name=%s imps[%s] +str%s -str%s'%(a,b,x['size'],y['size'],dl,cond,len(x['callees']),len(y['callees']),(x['name'] or '')[16:50],'; '.join(imp)[:160],sorted(sb-sa)[:3],sorted(sa-sb)[:3])
    out.write(line+'\n')
out.close()
print(len(rows),'changed pairs written')
tot=collections.Counter()
for dl,a,b,x,y,cond,d in rows:
    for k in ('fwrite','fputc','mutex','atrace','memset','memcpy'):
        tot[k]+=sum(1 for i in y['imps'] if k in i)-sum(1 for i in x['imps'] if k in i)
print('net import-call deltas across changed fns:',dict(tot))
