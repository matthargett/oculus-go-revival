import sys,re,itertools
target=int(sys.argv[1],16)
toks=set()
for f in sys.argv[2:]:
    for l in open(f,errors='replace'):
        l=l.strip()
        if re.fullmatch(r'[A-Za-z0-9_.\-/]{3,60}',l):
            for t in re.split(r'[._/\-]',l.lower()):
                if 2<=len(t)<=12 and re.fullmatch(r'[a-z0-9]+',t): toks.add(t)
toks|=set('debug vendor persist sys ro qgl vk vulkan adreno gfx qcom config settings setting dev driver graphics gpu qti hw egl gles test override ext extension extensions enable feature log vkdev msm hwui profiler scope lnx kgsl opt cfg app qglinternal internal'.split())
toks=sorted(toks); print('tokens',len(toks),file=sys.stderr)
def step(h,s):
    for c in s.encode(): h=(c^(((h<<5)|(h>>27))&0xffffffff))
    return h
found=[]
for sep in '._':
    H1={t:step(0,t+sep) for t in toks}
    for t,h in H1.items():
        if h==target: found.append(t+sep)
    # two tokens
    suf=[(t,(t+sep).encode()) for t in toks]
    for t1,h1 in H1.items():
        for t2,b in suf:
            h=h1
            for c in b: h=(c^(((h<<5)|(h>>27))&0xffffffff))
            if h==target: found.append(t1+sep+t2+sep)
print(found)
