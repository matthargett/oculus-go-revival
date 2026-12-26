import itertools,sys
def h(s,h0=0):
    x=h0
    for c in s.lower().encode(): x=(c ^ (((x>>27)|(x<<5))&0xffffffff))&0xffffffff
    return x
def rol(x,n): n%=32; return ((x<<n)|(x>>(32-n)))&0xffffffff
T=int(sys.argv[1],16); S={rol(T,i) for i in range(32)}
toks=['persist','ro','vendor','debug','sys','qcom','graphics','gfx','adreno','vulkan','qgl','vk','driver','config','settings','gpu','hw','egl','gles','log','dev','test','qti','display','setting','prop','override','internal','drv','app','profile','hal','kgsl','gsl','msm','system','odm','sf','game','adrenovk','vkdrv','qc','qualcomm','snapdragon','perf','dbg','cfg']
maxn=int(sys.argv[2])
for n in range(1,maxn+1):
    for c in itertools.product(toks,repeat=n):
        s='.'.join(c)
        x=h(s)
        if x in S: print('HIT',repr(s))
        if h('.',x) in S: print('HIT',repr(s+'.'))
        if h('_',x) in S: print('HIT',repr(s+'_'))
print('done')
