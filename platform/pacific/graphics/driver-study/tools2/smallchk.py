# compact list of small pure insertions that look like null/bounds guards
import sys,re
f=sys.argv[1]; minsim=float(sys.argv[2]) if len(sys.argv)>2 else 0.8
cur=None; hunk=None; out=[]
def flush():
    global hunk
    if hunk and cur:
        olds=[l for l in hunk if l[0]=='-']; news=[l for l in hunk if l[0]=='+']; ctx=[l for l in hunk if l[0]=='c']
        if len(news)<=5 and len(olds)<=2:
            txt=' ; '.join(n[1] for n in news)
            if re.search(r'\bcbn?z x\d+|b\.(hs|hi|lo|ls) |cbn?z w\d+',txt):
                after=[c[1] for c in ctx[3:]]
                out.append('%s sim=%s %s | NEW %s | then %s'%(cur[0],cur[1],cur[2][:30],txt,' ; '.join(after)[:70]))
    hunk=None
for l in open(f):
    m=re.match(r'#### ([0-9a-f]+ -> [0-9a-f]+)\s+size \S+\s+sim=([\d.]+)\s+name=(.*)',l)
    if m:
        flush(); cur=(m.group(1).replace(' ',''),m.group(2),m.group(3).strip()) if float(m.group(2))>=minsim else None; continue
    if l.startswith('  -- '): flush(); hunk=[]; continue
    if hunk is None: continue
    s=l.strip()
    if s.startswith('ctx'): hunk.append(('c',s[3:].strip()))
    elif s.startswith('- old'): hunk.append(('-',s[5:].strip()))
    elif s.startswith('+ new'): hunk.append(('+',s[5:].strip()))
flush()
print('\n'.join(out))
