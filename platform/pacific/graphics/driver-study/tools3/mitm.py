import itertools,sys
A='abcdefghijklmnopqrstuvwxyz._0123456789'
def h(s,x=0):
    for c in s.encode(): x=(c ^ (((x>>27)|(x<<5))&0xffffffff))&0xffffffff
    return x
def rol(x,n): n%=32; return ((x<<n)|(x>>(32-n)))&0xffffffff
T=int(sys.argv[1],16); S=[rol(T,i) for i in range(32)]
maxn=int(sys.argv[2])
tabs={0:{0:['']}}
def tab(k):
    if k not in tabs:
        d={}
        for c in itertools.product(A,repeat=k):
            s=''.join(c); d.setdefault(h(s),[]).append(s)
        tabs[k]=d
    return tabs[k]
for n in range(1,maxn+1):
    kb=n//2; ka=n-kb; ta=tab(ka); tb=tab(kb); hits=[]
    for ha,la in ta.items():
        r=rol(ha,5*kb)
        for t in S:
            x=t^r
            if x in tb:
                for a in la:
                    for b in tb[x]: hits.append(a+b)
    print(n,len(hits),hits[:60]); sys.stdout.flush()
