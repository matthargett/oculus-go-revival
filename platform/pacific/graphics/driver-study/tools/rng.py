import sys,re
lst,a,b=sys.argv[1],int(sys.argv[2],16),int(sys.argv[3],16)
mx=int(sys.argv[4]) if len(sys.argv)>4 else 200
n=0
for l in open(lst):
    m=re.match(r'\s+([0-9a-f]+):\s',l)
    if not m: continue
    x=int(m.group(1),16)
    if x>=b: break
    if x>=a:
        print(l.rstrip()); n+=1
        if n>=mx: break
