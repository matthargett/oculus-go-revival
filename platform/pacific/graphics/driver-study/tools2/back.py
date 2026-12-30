# back.py <build> addr[,addr..] : map a function start in a later build back along the chain to 384; prints names
import sys,json,pickle,re
R='work/'
order=['384','415','415b','490','502a','502b','502c','502d','502e']
mj={('384','415'):R+'out/vk_match.json',('415','415b'):R+'out2/m_415_415b.json',('415b','490'):R+'out2/m_415b_490.json',('490','502a'):R+'out2/m_490_502a.json',('502a','502b'):R+'out2/m_502a_502b.json',('502b','502c'):R+'out2/m_502b_502c.json',('502c','502d'):R+'out2/m_502c_502d.json',('502d','502e'):R+'out2/m_502d_502e.json'}
pk={'384':R+'out/vk384.pkl','415':R+'out/vk415.pkl'}
for k in order[2:]: pk[k]=R+'out2/vk%s.pkl'%k
_inv={}
def inv(a,b):
    if (a,b) not in _inv:
        M=json.load(open(mj[(a,b)]))['match']; _inv[(a,b)]={int(v,16):int(k,16) for k,v in M.items()}
    return _inv[(a,b)]
_F={}
def F(k):
    if k not in _F: _F[k]=pickle.load(open(pk[k],'rb'))['funcs']
    return _F[k]
def short(n):
    m=re.match(r'_ZN11qglinternal\d+(vk[A-Za-z0-9]+?)E',n or ''); return m.group(1) if m else ''
def back(build,addr):
    i=order.index(build); path=[(build,addr)]
    while i>0:
        m=inv(order[i-1],order[i])
        if addr not in m: break
        addr=m[addr]; i-=1; path.append((order[i],addr))
    return path
if __name__=='__main__':
    b=sys.argv[1]
    for a in sys.argv[2].split(','):
        p=back(b,int(a,16)); nm=''
        for k,x in p:
            f=F(k).get(x)
            if f and short(f['name']): nm=short(f['name'])
        print(' <- '.join('%s:%x(%d)'%(k,x,F(k)[x]['size'] if x in F(k) else -1) for k,x in p),nm)
