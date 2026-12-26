import sys,pickle
p=pickle.load(open(sys.argv[1],'rb')); fs=p['funcs']
for x in sys.argv[2:]:
    a=int(x,16)
    for fa,f in fs.items():
        if fa<=a<fa+f['size']:
            print(hex(fa),hex(fa+f['size']),f['size'],f['name'],'callees',[hex(c) for c in f['callees']][:40],'imps',sorted(set(f['imps'])),'strs',f['strs'][:10])
            print(' callers',[(hex(c),g['name']) for c,g in fs.items() if fa in g['callees']])
