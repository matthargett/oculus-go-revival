# jt.py lib all.s out.txt : decode "adr base; ldrb/ldrh off,[tbl,idx(,lsl#1)]; add base,base,off,lsl#2; br" jump tables
import re,sys,struct
sys.path.insert(0,'tools2'); sys.path.insert(0,'tools')
import anal2
b=anal2.Bin(sys.argv[1])
ins=re.compile(r'^\s*([0-9a-f]+):\s+(\S+)\s*(.*)$'); P=[]
for l in open(sys.argv[2]):
    m=ins.match(l)
    if m: P.append((int(m.group(1),16),m.group(2),m.group(3).split('//')[0].split('<')[0].strip()))
def W(r): return 'w'+r[1:]
res=[]; fail=0
for i,(a,op,ar) in enumerate(P):
    if op!='br': continue
    r=ar; base=None; offreg=None; tbl=None; idx=None; sz=None; signed=False; k=None
    f=b.func_at(a)
    if not f: fail+=1; continue
    fend=f+b.funcs[b.fstarts.index(f)][1]
    for j in range(i-1,max(i-12,0),-1):
        a2,op2,ar2=P[j]
        m=re.match(r'(x\d+), (x\d+), (?:x|w)(\d+), (?:lsl|uxtw|sxtw) #0x2$',ar2) or re.match(r'(x\d+), (x\d+), (?:x|w)(\d+), lsl #2$',ar2)
        if op2=='add' and m and m.group(1)==r: basereg=m.group(2); offreg=m.group(3); k=j; break
    if k is None: fail+=1; continue
    # find adr basereg, ldr* offreg
    for j in range(k-1,max(k-14,0),-1):
        a2,op2,ar2=P[j]
        m=re.match(r'(x\d+), 0x([0-9a-f]+)$',ar2)
        if op2=='adr' and m and m.group(1)==basereg and base is None: base=int(m.group(2),16)
        m=re.match(r'w(\d+), \[(x\d+), (?:x|w)(\d+)(?:, (?:lsl|uxtw|sxtw)(?: #(?:0x)?1)?)?\]$',ar2)
        if op2 in('ldrb','ldrh','ldrsh','ldrsb') and m and m.group(1)==offreg and sz is None:
            sz=1 if op2 in('ldrb','ldrsb') else 2; signed=op2.startswith('ldrs'); tblreg=m.group(2); idx=m.group(3); kl=j
    if base is None or sz is None: fail+=1; continue
    # table address: backward adrp+add for tblreg
    page=None
    for j in range(kl-1,max(kl-60,0),-1):
        a2,op2,ar2=P[j]
        m=re.match(r'(x\d+), (x\d+), #0x([0-9a-f]+)$',ar2)
        if op2=='add' and m and m.group(1)==tblreg and tbl is None and page is None: lo=int(m.group(3),16); src=m.group(2); page=('need',src); continue
        m=re.match(r'(x\d+), 0x([0-9a-f]+)$',ar2)
        if op2=='adrp' and m and page and page[0]=='need' and m.group(1)==page[1]: tbl=int(m.group(2),16)+lo; break
    if tbl is None: fail+=1; continue
    # bound
    n=None
    for j in range(kl-1,max(kl-80,0),-1):
        a2,op2,ar2=P[j]
        m=re.match(r'w(\d+), #0x([0-9a-f]+)$',ar2)
        if op2=='cmp' and m and m.group(1)==idx: n=int(m.group(2),16)+1; break
        m=re.match(r'w(\d+), w\d+, #(?:0x)?([0-9a-f]+), #(?:0x)?([0-9a-f]+)$',ar2)
        if op2=='ubfx' and m and m.group(1)==idx: n=1<<int(m.group(3),16); break
        m=re.match(r'w(\d+), w\d+, #0x([0-9a-f]+)$',ar2)
        if op2=='and' and m and m.group(1)==idx and (int(m.group(2),16)&(int(m.group(2),16)+1))==0: n=int(m.group(2),16)+1; break
        m=re.match(r'[wx](\d+)\b',ar2)
        if m and m.group(1)==idx and op2 not in('cmp','str','stp','cbz','cbnz','tst','ccmp','strb','strh','stur','tbz','tbnz'): break
    o=b.off(tbl); tg=[]
    cnt=n if n else 64
    for t in range(cnt):
        v=struct.unpack_from('<b' if (sz==1 and signed) else '<B' if sz==1 else '<h' if signed else '<H',b.data,o+t*sz)[0]
        x=base+4*v
        if not (f<=x<fend):
            if n: tg=None
            break
        tg.append(x)
    if not tg: fail+=1; continue
    res.append((a,f,n is not None,tg))
out=open(sys.argv[3],'w')
for a,f,ex,tg in res: out.write('%x %x %d %s\n'%(a,f,ex,','.join('%x'%t for t in tg)))
print('tables',len(res),'exact-bound',sum(1 for r in res if r[2]),'failed',fail,'br total',sum(1 for p in P if p[1]=='br'))
