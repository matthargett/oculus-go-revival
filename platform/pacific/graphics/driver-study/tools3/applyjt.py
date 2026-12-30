# applyjt.py <jtfile> : add jump-table overrides (targets decoded outside) and rebuild function bodies
from ghidra.program.model.pcode import JumpTable
from ghidra.program.model.symbol import RefType, SourceType
from ghidra.app.cmd.disassemble import DisassembleCommand
from ghidra.app.cmd.function import CreateFunctionCmd
from java.util import ArrayList
args=getScriptArgs()
af=currentProgram.getAddressFactory(); base=currentProgram.getImageBase().getOffset()
fm=currentProgram.getFunctionManager(); rm=currentProgram.getReferenceManager(); listing=currentProgram.getListing()
def A(x): return af.getDefaultAddressSpace().getAddress(x+base)
T=[]
for line in open(args[0]):
    p=line.split(); T.append((int(p[0],16),int(p[1],16),[int(x,16) for x in p[3].split(',')]))
funcs=set(); nf=0
for br,fa,tg in T:
    for t in sorted(set(tg)):
        ta=A(t)
        if listing.getInstructionAt(ta) is None:
            DisassembleCommand(ta,None,True).applyTo(currentProgram,monitor)
        rm.addMemoryReference(A(br),ta,RefType.COMPUTED_JUMP,SourceType.USER_DEFINED,0)
    f=fm.getFunctionAt(A(fa))
    if f is None: nf+=1
    else: funcs.add(fa)
for rnd in range(2):
    for fa in funcs:
        f=fm.getFunctionAt(A(fa))
        try: CreateFunctionCmd.fixupFunctionBody(currentProgram,f,monitor)
        except: pass
n=0; bad=0
for br,fa,tg in T:
    f=fm.getFunctionAt(A(fa))
    if f is None: continue
    al=ArrayList()
    for t in tg: al.add(A(t))
    try:
        JumpTable(A(br),al,True).writeOverride(f); n+=1
    except:
        bad+=1
print('applyjt: overrides %d failed %d no-func %d functions %d'%(n,bad,nf,len(funcs)))
