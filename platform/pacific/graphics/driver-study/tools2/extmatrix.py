import sys,json
sys.path.insert(0,'work/tools2')
import gpuinfo_report2 as g
cols=[]
for spec in sys.argv[1:]:
    label,path=spec.split('=',1); r=g.parse(path); d=r['device']
    cols.append((label,d.get('Driver version'),d.get('Display Name'),d.get('Version'),dict(r['dev_ext']),d.get('android.BuildID',''),d.get('API Version')))
allx=sorted(set(e for c in cols for e in c[4]))
print('columns:')
for i,c in enumerate(cols): print('  [%d] %s: driver %s api %s, %s, Android %s build %s, %d device exts'%(i,c[0],c[1],c[6],c[2],c[3],c[5],len(c[4])))
print('%-52s %s'%('extension',' '.join('%2d'%i for i in range(len(cols)))))
for e in allx:
    print('%-52s %s'%(e,' '.join((' Y' if e in c[4] else ' .') for c in cols)))
