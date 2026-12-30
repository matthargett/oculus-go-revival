# defchain.py all.s addr reg [depth] : print backward definition chain (linear) for reg at addr
import re,sys
ins=re.compile(r'^\s*([0-9a-f]+):\s+(\S+)\s*(.*)$'); P=[]; idx={}
for l in open(sys.argv[1]):
    m=ins.match(l)
    if m:
        a=int(m.group(1),16); idx[a]=len(P); P.append((a,m.group(2),re.sub(r'<[^>]*>','',m.group(3)).strip()))
def chain(addr,reg,depth=3,maxback=60,ind=0,seen=None):
    i=idx[addr]; n=reg[1:]
    for j in range(i-1,max(i-maxback,0),-1):
        a,op,ar=P[j]
        if op in('ret','b','br'): print(' '*ind+'  (flow break at %x)'%a); return
        m=re.match(r'([wx])(\d+)\b',ar)
        if m and m.group(2)==n and op not in('str','stur','strb','strh','stp','cmp','cbz','cbnz','tst','tbz','tbnz','ccmp','cmn','blr','bl') :
            print(' '*ind+'%x: %s %s'%(a,op,ar))
            if depth>0:
                srcs=re.findall(r'\b([wx]\d+)\b',ar.split(',',1)[1] if ',' in ar else '')
                for s in dict.fromkeys(srcs):
                    if s[1:]!=n and op not in('ldr','ldrb','ldrh','ldur','ldrsw','adrp','adr'): chain(a,s,depth-1,maxback,ind+3)
                    elif s[1:]==n: chain(a,s,depth-1,maxback,ind+3)
            return
        if op in('bl','blr') and int(n)<18: print(' '*ind+'  (call at %x clobbers)'%a); return
    print(' '*ind+'  (no def in window for %s)'%reg)
if __name__=='__main__':
    for spec in sys.argv[2:]:
        a,r=spec.split(':'); print('== %s %s'%(a,r)); chain(int(a,16),r)
