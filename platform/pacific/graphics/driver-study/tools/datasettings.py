# For the ".data string table" settings parser: map (table offset -> string) -> destination field offset.
import sys,struct,re,pickle
sys.path.insert(0,'work/tools')
import anal
from capstone import Cs, CS_ARCH_ARM64, CS_MODE_ARM
from capstone.arm64 import *
path,start,end,tbl=sys.argv[1],int(sys.argv[2],16),int(sys.argv[3],16),int(sys.argv[4],16)
b=anal.Bin(path); md=Cs(CS_ARCH_ARM64,CS_MODE_ARM); md.detail=True
code=b.data[b.off(start):b.off(end)]
R={}; cur=None; out=[]
for ins in md.disasm(code,start):
    m=ins.mnemonic; ops=ins.operands
    if m in('mov','movz') and len(ops)==2 and ops[1].type==ARM64_OP_IMM: R[ins.reg_name(ops[0].reg)[1:]]=ops[1].imm<<(ops[1].shift.value if ops[1].shift.type else 0)
    elif m=='movk':
        k=ins.reg_name(ops[0].reg)[1:]
        if k in R: R[k]=(R[k]&~(0xffff<<ops[1].shift.value))|(ops[1].imm<<ops[1].shift.value)
    elif m=='orr' and len(ops)==3 and ops[2].type==ARM64_OP_IMM and ins.reg_name(ops[1].reg) in('wzr','xzr'): R[ins.reg_name(ops[0].reg)[1:]]=ops[2].imm
    elif m in('ldrb','add') and ins.op_str.count('x20'):
        if m=='ldrb':
            mo=ops[1].mem
            if ins.reg_name(mo.base)=='x20':
                off=mo.disp+(R.get(ins.reg_name(mo.index)[1:],None) if mo.index else 0) if (not mo.index or ins.reg_name(mo.index)[1:] in R) else None
                cur=(ins.address,off)
        elif m=='add' and len(ops)==3 and ins.reg_name(ops[1].reg)=='x20':
            if ops[2].type==ARM64_OP_IMM: cur=(ins.address,ops[2].imm<<(ops[2].shift.value if ops[2].shift.type else 0))
            elif ops[2].type==ARM64_OP_REG and ins.reg_name(ops[2].reg)[1:] in R: cur=(ins.address,R[ins.reg_name(ops[2].reg)[1:]])
    elif m in('str','strb','stur') and ops[1].type==ARM64_OP_MEM and cur and cur[1] is not None:
        mo=ops[1].mem
        if ins.reg_name(mo.base) not in('sp','x29') and not mo.index:
            out.append((cur[1],mo.disp,ins.address,cur[0])); 
    if m in('bl',):
        # string/num parse helpers; destination store follows
        pass
    try:
        _,wr=ins.regs_access()
        if m not in('mov','movz','movk','orr'):
            for r in wr:
                n=ins.reg_name(r)
                if n and n[0] in 'xw' and n[1:].isdigit(): R.pop(n[1:],None)
    except Exception: pass
res={}
for off,field,a,la in out:
    s=b.data[b.off(tbl+off):b.off(tbl+off)+64].split(b'\0')[0]
    res.setdefault(field,(off,s.decode('latin1'),a,la))
pickle.dump(res,open(sys.argv[5],'wb'))
print(len(res),'fields; non-empty default strings:',sum(1 for v in res.values() if v[1]))
lo,hi=int(sys.argv[6],16),int(sys.argv[7],16)
for f in sorted(res):
    if lo<=f<hi: print(' field +0x%x <- table+0x%x %r (ldrb@%x store@%x)'%(f,res[f][0],res[f][1],res[f][3],res[f][2]))
