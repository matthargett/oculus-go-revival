import sys,pickle
p=pickle.load(open(sys.argv[1],'rb')); fs=p['funcs']
import bisect
st=sorted(fs)
for x in sys.argv[2:]:
    a=int(x,16); i=bisect.bisect_right(st,a)-1; f=fs[st[i]]
    print(x,'in',hex(f['addr']),hex(f['size']),f['name'])
