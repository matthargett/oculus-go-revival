# defs.py lib func.c lo hi [imagebase] : sequentially evaluate constant stores "*(T *)(lVarN + 0xOFF) = v;" in a decompiled function
import re,sys,struct
sys.path.insert(0,'tools2'); sys.path.insert(0,'tools')
import anal2
def run(lib,cfile,lo,hi,stop=None,base=0x100000):
    b=anal2.Bin(lib); V={}; M={}; order=[]
    def val(tok,size):
        tok=tok.strip()
        m=re.match(r'^\(?(?:undefined\d|u?int|u?long|float)?\)?\s*(0x[0-9a-f]+|\d+)$',tok)
        if m: return int(m.group(1),0)
        m=re.match(r'^_?(?:DAT|UNK)_([0-9a-f]+)$',tok)
        if m:
            o=b.off(int(m.group(1),16)-base)
            return int.from_bytes(b.data[o:o+size],'little') if o is not None else None
        m=re.match(r'^SUB84\((\w+),0\)$',tok)
        if m: tok=m.group(1)
        if tok in V: return V[tok]
        return None
    for l in open(cfile):
        l=re.sub(r'^\s*\d+:\s*','',l.rstrip())
        if stop and stop in l: break
        m=re.match(r'^\s*(\w+) = (.+);$',l)
        if m and not l.lstrip().startswith('*'):
            V[m.group(1)]=val(m.group(2),8); continue
        m=re.match(r'^\s*\*\((\w+) \*\)\((\w+) \+ (0x[0-9a-f]+|\d+)\) = (.+);$',l)
        if m:
            sz={'undefined8':8,'undefined4':4,'int':4,'uint':4,'long':8,'ulong':8,'undefined2':2,'undefined1':1,'float':4}.get(m.group(1))
            if not sz: continue
            off=int(m.group(3),0)
            if lo<=off<hi:
                v=val(m.group(4),sz)
                for k in range(0,sz,4):
                    M[off+k]=None if v is None else (v>>(8*k))&0xffffffff
                    order.append(off+k)
    return M
if __name__=='__main__':
    M=run(sys.argv[1],sys.argv[2],int(sys.argv[3],0),int(sys.argv[4],0),sys.argv[5] if len(sys.argv)>5 else None)
    for k in sorted(M): print('%#x %s'%(k,'?' if M[k] is None else hex(M[k])))
