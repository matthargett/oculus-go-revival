# Abstract linear interpretation of the settings-defaults initialiser (static; reads bytes only).
# usage: setdef.py lib start end  -> dumps BASE-relative constant writes
import sys,struct,pickle
sys.path.insert(0,'work/tools')
import anal
from capstone import Cs, CS_ARCH_ARM64, CS_MODE_ARM
from capstone.arm64 import *
def run(path,start,end,basereg_load=(20,0x78)):
    b=anal.Bin(path); md=Cs(CS_ARCH_ARM64,CS_MODE_ARM); md.detail=True
    code=b.data[b.off(start):b.off(end)]
    R={}; V={}; S={}; mem={}; branches=[]
    def rn(ins,r):
        n=ins.reg_name(r)
        return n
    def getr(n):
        if n in('xzr','wzr'): return 0
        if n=='sp': return ('SP',0)
        k=n[1:]
        v=R.get(k)
        if n[0]=='w' and isinstance(v,int): v&=0xffffffff
        return v
    def setr(n,v):
        if n in('xzr','wzr'): return
        if n[0]=='w' and isinstance(v,int): v&=0xffffffff
        R[n[1:]]=v
    def vsize(n): return {'q':16,'d':8,'s':4,'x':8,'w':4,'b':1,'h':2}[n[0]]
    def rdmem(addr,size):
        if isinstance(addr,int):
            o=b.off(addr)
            return b.data[o:o+size] if o is not None else None
        if isinstance(addr,tuple) and addr[0]=='SP':
            v=S.get(addr[1]); 
            return v[:size] if v is not None and len(v)>=size else None
        if isinstance(addr,tuple) and addr[0]=='BASE':
            bs=bytes(mem.get(addr[1]+i,256) if mem.get(addr[1]+i) is not None else 0 for i in range(size)) if all((addr[1]+i) in mem for i in range(size)) else None
            return bs
        return None
    def wrmem(addr,bs,a):
        if bs is None: 
            if isinstance(addr,tuple) and addr[0]=='BASE': mem[('unk',addr[1])]=a
            if isinstance(addr,tuple) and addr[0]=='SP': S.pop(addr[1],None)
            return
        if isinstance(addr,tuple) and addr[0]=='SP': S[addr[1]]=bs
        elif isinstance(addr,tuple) and addr[0]=='BASE':
            for i,c in enumerate(bs): mem[addr[1]+i]=c
    def ea(ins,op):
        m=op.mem; base=getr(rn(ins,m.base))
        idx=getr(rn(ins,m.index)) if m.index else 0
        if base is None or idx is None: return None
        off=m.disp+(idx if isinstance(idx,int) else 0)
        if isinstance(idx,tuple): return None
        if isinstance(base,int): return base+off
        return (base[0],base[1]+off)
    def tobytes(n,v):
        sz=vsize(n)
        if n[0] in 'xw':
            if isinstance(v,int): return struct.pack('<Q',v&0xffffffffffffffff)[:sz]
            return None
        return v[:sz] if isinstance(v,(bytes,bytearray)) and len(v)>=sz else None
    def getv(n):
        if n[0] in 'xw': return getr(n)
        return V.get(n[1:])
    def setv(n,bs):
        if n[0] in 'xw': setr(n,int.from_bytes(bs,'little') if bs is not None else None)
        else: V[n[1:]]=(bs+b'\0'*16)[:16] if bs is not None else None
    for ins in md.disasm(code,start):
        m=ins.mnemonic; ops=ins.operands; a=ins.address
        try:
            if m=='adrp': setr(rn(ins,ops[0].reg),ops[1].imm)
            elif m=='adr': setr(rn(ins,ops[0].reg),ops[1].imm)
            elif m in('mov','movz') and ops[1].type==ARM64_OP_IMM: setr(rn(ins,ops[0].reg),ops[1].imm<<(ops[1].shift.value if ops[1].shift.type else 0))
            elif m=='mov' and ops[1].type==ARM64_OP_REG:
                d=rn(ins,ops[0].reg); s=rn(ins,ops[1].reg)
                if d[0] in 'xw' or d=='sp': setr(d,getr(s))
                else: V[d[1:]]=None
            elif m=='movk':
                d=rn(ins,ops[0].reg); v=getr(d); sh=ops[1].shift.value
                setr(d,(v&~(0xffff<<sh))|(ops[1].imm<<sh) if isinstance(v,int) else None)
            elif m=='orr' and len(ops)==3 and ops[2].type==ARM64_OP_IMM and rn(ins,ops[1].reg) in('wzr','xzr'): setr(rn(ins,ops[0].reg),ops[2].imm)
            elif m=='movi':
                d=rn(ins,ops[0].reg); imm=ops[1].imm; s=ins.op_str
                if '.2d' in s: bs=struct.pack('<Q',imm&0xffffffffffffffff)*2
                elif '.4s' in s: bs=struct.pack('<I',(imm<<(ops[1].shift.value if ops[1].shift.type else 0))&0xffffffff)*4
                elif '.2s' in s: bs=struct.pack('<I',imm&0xffffffff)*2+b'\0'*8
                elif '.16b' in s: bs=bytes([imm&0xff])*16
                else: bs=None
                V[d[1:]]=bs
            elif m=='add' and len(ops)==3 and ops[2].type==ARM64_OP_IMM:
                v=getr(rn(ins,ops[1].reg)); imm=ops[2].imm<<(ops[2].shift.value if ops[2].shift.type else 0)
                setr(rn(ins,ops[0].reg),None if v is None else (v+imm if isinstance(v,int) else (v[0],v[1]+imm)))
            elif m in('ldr','ldur') and ops[1].type==ARM64_OP_MEM:
                d=rn(ins,ops[0].reg); mo=ops[1].mem
                if rn(ins,mo.base)=='x%d'%basereg_load[0] and mo.disp==basereg_load[1]: setr(d,('BASE',0))
                else:
                    e=ea(ins,ops[1]); setv(d,rdmem(e,vsize(d)) if e is not None else None)
                    if d[0]=='w' and R.get(d[1:]) is not None and not isinstance(R[d[1:]],int): R[d[1:]]=None
            elif m=='ldp' and ops[2].type==ARM64_OP_MEM:
                e=ea(ins,ops[2]); d0=rn(ins,ops[0].reg); d1=rn(ins,ops[1].reg); sz=vsize(d0)
                for i,d in enumerate((d0,d1)):
                    ee=None if e is None else (e+i*sz if isinstance(e,int) else (e[0],e[1]+i*sz))
                    setv(d,rdmem(ee,sz) if ee is not None else None)
            elif m in('str','stur') and ops[1].type==ARM64_OP_MEM:
                s=rn(ins,ops[0].reg); e=ea(ins,ops[1])
                if e is not None: wrmem(e,tobytes(s,getv(s)),a)
            elif m=='stp' and ops[2].type==ARM64_OP_MEM:
                e=ea(ins,ops[2]); s0=rn(ins,ops[0].reg); s1=rn(ins,ops[1].reg); sz=vsize(s0)
                if e is not None:
                    for i,s in enumerate((s0,s1)):
                        ee=e+i*sz if isinstance(e,int) else (e[0],e[1]+i*sz)
                        wrmem(ee,tobytes(s,getv(s)),a)
            elif m in('bl','blr'):
                for k in list(R):
                    if k.isdigit() and int(k)<19: R.pop(k)
                for k in list(V):
                    if not (8<=int(k)<=15): V.pop(k)
            elif m.startswith('b.') or m in('cbz','cbnz','tbz','tbnz','b','br','ret'): branches.append((a,m,ins.op_str))
            else:
                # unknown instruction: invalidate written GPRs
                _,wr=ins.regs_access()
                for r in wr:
                    n=ins.reg_name(r)
                    if n and n[0] in 'xw' and n[1:].isdigit(): R.pop(n[1:],None)
                    elif n and n[0] in 'qdsv' and n[1:].isdigit(): V.pop(n[1:],None)
        except Exception as ex:
            print('ERR',hex(a),m,ins.op_str,ex)
    return mem,branches
if __name__=='__main__':
    path,start,end=sys.argv[1],int(sys.argv[2],16),int(sys.argv[3],16)
    mem,br=run(path,start,end)
    print('branches in range:',[(hex(a),m,o) for a,m,o in br][:20])
    pickle.dump(mem,open(sys.argv[4],'wb'))
    def u32(o): 
        return struct.unpack('<I',bytes(mem[o+i] for i in range(4)))[0] if all((o+i) in mem for i in range(4)) else None
    n=int(sys.argv[5]); base=int(sys.argv[6],16)
    tab=pickle.load(open(sys.argv[7],'rb'))
    print('idx name supported hidden kind specVersion')
    for i,o,name in tab:
        print('%2d %-52s sup=%s hid=%s kind=%s ver=%s'%(i,name,u32(base+4*i),u32(base+4*n+4*i),u32(base+8*n+4*i),u32(base+12*n+4*i)))
