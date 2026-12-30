# trace function addresses through a chain of match jsons: trace.py addr m1.json m2.json ...
import sys,json
addrs=[int(x,16) for x in sys.argv[1].split(',')]
for a in addrs:
    cur=a; path=['%x'%a]
    for mf in sys.argv[2:]:
        M=json.load(open(mf)); m=M['match']; k=hex(cur)
        if k not in m: path.append('LOST'); break
        cur=int(m[k],16); path.append('%x(%s)'%(cur,M['how'].get(k,'?').split(' ')[0]+('=' if k in M['ident'] else '')))
    print(' -> '.join(path))
