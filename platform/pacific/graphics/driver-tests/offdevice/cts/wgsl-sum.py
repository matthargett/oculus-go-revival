# SPDX-License-Identifier: Apache-2.0
import json,glob,sys,collections
def load(pat): return {r['file']:r for f in sorted(glob.glob(pat)) for r in map(json.loads,open(f))}
rig=load(sys.argv[1]); host=load(sys.argv[2])
def bad(s): return s.get('internal') or s.get('thrown') or s.get('oom')
died=[r for r in rig.values() if 'died' in r]
st=[(r['file'],s) for r in rig.values() for s in r.get('stages',[])]
print('rig: files',len(rig),'rejected by Dawn',sum('rejected' in r for r in rig.values()),'process died',len(died),'adapter level',collections.Counter(r.get('level') for r in rig.values()))
print('rig: stages',len(st),'driver built pipeline',sum(1 for f,s in st if not bad(s) and not s.get('validation')),'Dawn validation (not a driver result)',sum(1 for f,s in st if s.get('validation')),'driver/internal error',sum(1 for f,s in st if bad(s)))
for r in died: print(' DIED',r['file'],'rc',r['died'],(r['crash'] or r['tail'][-300:])[:500])
for f,s in st:
    if bad(s): print(' ERROR',f,s['stage'],s['name'],(s.get('internal') or s.get('thrown') or s.get('oom'))[:300])
# differences from the host control
hs={(r['file'],s['stage'],s['name']):s for r in host.values() for s in r.get('stages',[])}
diff=0
for f,s in st:
    h=hs.get((f,s['stage'],s['name']))
    if h is None or bool(h.get('validation'))!=bool(s.get('validation')) or bool(bad(h))!=bool(bad(s)):
        diff+=1; print(' DIFF vs host',f,s['stage'],s['name'],'rig:',(s.get('validation') or bad(s) or 'ok')[:160],'| host:',('missing' if h is None else (h.get('validation') or bad(h) or 'ok'))[:100])
print('stages differing from host control:',diff,'; files rejected on rig only:',[f for f,r in rig.items() if 'rejected' in r and 'rejected' not in host.get(f,{})][:10])
ms=sorted(s['ms'] for f,s in st if not s.get('validation'))
print('pipeline build ms under qemu: median',ms[len(ms)//2],'p95',ms[int(len(ms)*.95)],'max',ms[-1])
