# Scan functions for pointer loaded via register-indexed load (table[idx]) and dereferenced without a null test.
# usage: unchk.py lib pkl fnaddr[,fnaddr...]
import sys,pickle,re
sys.path.insert(0,"work/tools2"); sys.path.insert(0,"work/tools")
import anal2,anal
from capstone import Cs, CS_ARCH_ARM64, CS_MODE_ARM
md=Cs(CS_ARCH_ARM64,CS_MODE_ARM)
b=anal.Bin(sys.argv[1]); F=pickle.load(open(sys.argv[2],'rb'))['funcs']
for fa in sys.argv[3].split(','):
    fa=int(fa,16); f=F[fa]
    ins=list(md.disasm(b.data[b.off(fa):b.off(fa)+f['size']],fa))
    tot=0;un=[]
    for i,x in enumerate(ins):
        m=re.match(r'x(\d+), \[x(\d+), x(\d+)(, lsl #3)?\]$',x.op_str)
        if x.mnemonic!='ldr' or not m: continue
        r=m.group(1); tot+=1; state='noderef'
        for j in range(i+1,min(i+14,len(ins))):
            y=ins[j]; s=y.op_str
            if y.mnemonic in('cbz','cbnz') and s.startswith('x%s,'%r): state='checked'; break
            if re.search(r'\[x%s[,\]]'%r,s): state='UNCHECKED@%x %s %s'%(y.address,y.mnemonic,s); break
            if re.match(r'[xw]%s,'%r,s) and y.mnemonic not in('str','stp','cmp','tst','ccmp','cmn','strb','strh','stur'): state='overwritten'; break
            if y.mnemonic in('b','ret','br') : state='flow'; break
            if y.mnemonic in ('bl','blr') and int(r)<19: state='call'; break
        if state.startswith('UNCH'): un.append('  %x: ldr %s -> %s'%(x.address,x.op_str,state))
    print('fn %x size %d: %d table loads, %d unchecked derefs'%(fa,f['size'],tot,len(un)))
    print('\n'.join(un))
