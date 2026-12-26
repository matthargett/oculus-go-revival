import sys,json,collections
for p in sys.argv[1:]:
    rows=json.load(open(p)); t=collections.defaultdict(set)
    for r in rows:
        if r['driver'].startswith('512.'): t[r['driver']].add('%s (A%s) #%s'%(r['device'],r['osver'],r['id']))
    print('==',p,len(rows),'reports')
    for v in sorted(t,key=lambda s:[int(x) for x in s.split('.')]): 
        l=sorted(t[v]); print('  %-10s n=%-3d %s'%(v,len(l),'; '.join(l[:6])+(' ...' if len(l)>6 else '')))
