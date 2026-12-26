# cf.py dec.c addr [regex] [ctx]: print function at addr (or only lines matching regex with ctx)
import re,sys
t=open(sys.argv[1]).read(); a=sys.argv[2]
m=re.search(r'^/\*@@ %s .*$'%a,t,re.M)
if not m: print('no function',a); sys.exit()
e=t.find('\n/*@@',m.end()); body=t[m.start():e if e>0 else len(t)].split('\n')
if len(sys.argv)<4:
    for i,l in enumerate(body): print('%5d: %s'%(i,l[:200]))
else:
    pat=re.compile(sys.argv[3]); ctx=int(sys.argv[4]) if len(sys.argv)>4 else 0
    print(body[0]); last=-1
    for i,l in enumerate(body):
        if pat.search(l):
            for j in range(max(last+1,i-ctx),min(len(body),i+ctx+1)): print('%5d: %s'%(j,body[j][:200]))
            last=max(last,i+ctx)
