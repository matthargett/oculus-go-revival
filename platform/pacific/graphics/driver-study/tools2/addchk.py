# Static: for each matched+changed function pair, align normalised instruction streams and report
# inserted hunks containing conditional branches / error returns / lock calls. Reads bytes only.
# usage: addchk.py m.json A.pkl B.pkl A.so B.so out.txt [maxfn]
import sys,json,pickle,difflib,re,struct
sys.path.insert(0,"work/tools2"); sys.path.insert(0,"work/tools")
import anal2,anal
from capstone import Cs, CS_ARCH_ARM64, CS_MODE_ARM
md=Cs(CS_ARCH_ARM64,CS_MODE_ARM)
M=json.load(open(sys.argv[1])); PA=pickle.load(open(sys.argv[2],'rb')); PB=pickle.load(open(sys.argv[3],'rb'))
A=PA['funcs']; B=PB['funcs']
ba=anal.Bin(sys.argv[4]); bb=anal.Bin(sys.argv[5])
m={int(a,16):int(b,16) for a,b in M['match'].items()}
def tgtname(P,t):
    if t in P['plt']: return 'plt:'+P['plt'][t]
    return None
def dis(b,P,f):
    code=b.data[b.off(f['addr']):b.off(f['addr'])+f['size']]
    out=[]
    for i in md.disasm(code,f['addr']):
        s=i.op_str
        if i.mnemonic in('bl','b') and s.startswith('#'):
            t=int(s[1:],16); n=tgtname(P,t)
            if n: norm=i.mnemonic+' '+n
            elif f['addr']<=t<f['addr']+f['size']: norm=i.mnemonic+' L'
            else: norm=i.mnemonic+' F'
        elif i.mnemonic in('cbz','cbnz','tbz','tbnz') or i.mnemonic.startswith('b.'):
            norm=i.mnemonic+' '+re.sub(r'#0x[0-9a-f]+$','L',re.sub(r'\b[xw](\d+)\b','r',s))
        elif i.mnemonic in('adrp','adr'):
            norm=i.mnemonic+' '+s.split(',')[0]+',P'
        else: norm=i.mnemonic+' '+re.sub(r'#-?0x[0-9a-f]+|#-?\d+','#',re.sub(r'\b[xw](\d+)\b','r',s))
        out.append((i.address,norm,'%s %s'%(i.mnemonic,s)))
    return out
COND=('cbz','cbnz','tbz','tbnz')
def iscond(n): return n.split()[0] in COND or n.startswith('b.')
rows=[]
for a,b in m.items():
    x=A[a]; y=B[b]
    if x['h']==y['h']: continue
    if x['size']>30000 and False: continue
    da=dis(ba,PA,x); db=dis(bb,PB,y)
    sm=difflib.SequenceMatcher(None,[n for _,n,_ in da],[n for _,n,_ in db],autojunk=False)
    ratio=sm.ratio()
    hunks=[]
    for tag,i1,i2,j1,j2 in sm.get_opcodes():
        if tag=='equal': continue
        olds=da[i1:i2]; news=db[j1:j2]
        nc=sum(1 for _,n,_ in news if iscond(n))-sum(1 for _,n,_ in olds if iscond(n))
        lock=sum(1 for _,n,_ in news if 'mutex' in n)-sum(1 for _,n,_ in olds if 'mutex' in n)
        if nc>0 or lock!=0:
            hunks.append((tag,i1,i2,j1,j2,nc,lock))
    if hunks: rows.append((ratio,a,b,x,y,hunks,da,db))
rows.sort(key=lambda r:-r[0])
out=open(sys.argv[6],'w')
for ratio,a,b,x,y,hunks,da,db in rows:
    out.write('\n#### %x -> %x  size %d->%d  sim=%.3f  name=%s\n'%(a,b,x['size'],y['size'],ratio,(x['name'] or y['name'] or '')[16:70]))
    if ratio<0.6: out.write('   (low similarity: %d hunks with added conditionals, not listed)\n'%len(hunks)); continue
    for tag,i1,i2,j1,j2,nc,lock in hunks[:12]:
        out.write('  -- %s old[%x..] new[%x..] +cond %d lock %+d\n'%(tag,da[min(i1,len(da)-1)][0],db[min(j1,len(db)-1)][0],nc,lock))
        for k in range(max(0,j1-3),j1): out.write('        ctx  %x: %s\n'%(db[k][0],db[k][2]))
        for k in range(i1,min(i2,i1+14)): out.write('      - old  %x: %s\n'%(da[k][0],da[k][2]))
        for k in range(j1,min(j2,j1+18)): out.write('      + new  %x: %s\n'%(db[k][0],db[k][2]))
        for k in range(j2,min(len(db),j2+2)): out.write('        ctx  %x: %s\n'%(db[k][0],db[k][2]))
out.close()
print(len(rows),'functions with added conditionals/locks;',sum(1 for r in rows if r[0]>=0.6),'with sim>=0.6')
