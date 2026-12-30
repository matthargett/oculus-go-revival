# Ghidra Jython script: multi-purpose query tool (static). args: out_file, then commands:
#   refs:ADDR[,ADDR]     list references to address(es) (with containing function, ref type)
#   dec:ADDR[,ADDR]      decompile function(s) containing ADDR
#   str:REGEX            find defined strings matching regex and list refs to them
#   fn:ADDR              function info (entry, size, callers)
#   ptrs:LO-HI           list pointer-sized data slots in [LO,HI) that point into executable memory
#   sym:REGEX            symbols matching
from ghidra.app.decompiler import DecompInterface
from ghidra.util.task import ConsoleTaskMonitor
import re
args=getScriptArgs()
out=open(args[0],'a')
fm=currentProgram.getFunctionManager(); rm=currentProgram.getReferenceManager(); mem=currentProgram.getMemory(); listing=currentProgram.getListing()
af=currentProgram.getAddressFactory()
base=currentProgram.getImageBase().getOffset()
def A(x): return af.getDefaultAddressSpace().getAddress(int(x,16)+base)
def off(a): return a.getOffset()-base
def fname(a):
    f=fm.getFunctionContaining(a)
    return ('%x %s'%(off(f.getEntryPoint()),f.getName())) if f else 'nofunc'
dec=None
def decomp(f):
    global dec
    if dec is None:
        dec=DecompInterface(); dec.openProgram(currentProgram)
    r=dec.decompileFunction(f,180,ConsoleTaskMonitor())
    return r.getDecompiledFunction().getC() if r.decompileCompleted() else 'DECOMP FAIL '+str(r.getErrorMessage())
out.write('#### program %s base %x\n'%(currentProgram.getName(),base))
for c in args[1:]:
    k,v=c.split(':',1)
    out.write('## %s\n'%c)
    if k=='refs':
        for x in v.split(','):
            a=A(x); out.write(' refs to %s:\n'%x)
            for r in rm.getReferencesTo(a):
                fa=r.getFromAddress()
                out.write('   from %x  %s  in %s\n'%(off(fa),r.getReferenceType(),fname(fa)))
    elif k=='dec':
        for x in v.split(','):
            f=fm.getFunctionContaining(A(x))
            if f is None: out.write(' no function at %s\n'%x); continue
            out.write('/* function %x %s size %d */\n'%(off(f.getEntryPoint()),f.getName(),f.getBody().getNumAddresses()))
            out.write(decomp(f)+'\n')
    elif k=='fn':
        for x in v.split(','):
            f=fm.getFunctionContaining(A(x))
            if f is None: out.write(' no function at %s\n'%x); continue
            out.write(' fn %x %s size %d\n'%(off(f.getEntryPoint()),f.getName(),f.getBody().getNumAddresses()))
            for r in rm.getReferencesTo(f.getEntryPoint()):
                out.write('   ref from %x %s in %s\n'%(off(r.getFromAddress()),r.getReferenceType(),fname(r.getFromAddress())))
    elif k=='str':
        rx=re.compile(v)
        it=listing.getDefinedData(True)
        while it.hasNext():
            d=it.next()
            if d.hasStringValue():
                s=str(d.getValue())
                if rx.search(s):
                    out.write(' str %x %r\n'%(off(d.getAddress()),s[:120]))
                    for r in rm.getReferencesTo(d.getAddress()):
                        out.write('    ref from %x in %s\n'%(off(r.getFromAddress()),fname(r.getFromAddress())))
    elif k=='ptrs':
        lo,hi=v.split('-'); a=int(lo,16)
        while a<int(hi,16):
            try:
                p=mem.getLong(A('%x'%a))
                t=af.getDefaultAddressSpace().getAddress(p)
                blk=mem.getBlock(t)
                if blk is not None and blk.isExecute(): out.write('   slot %x (+0x%x) -> %x %s\n'%(a,a-int(lo,16),p-base,fname(t)))
                else: out.write('   slot %x (+0x%x) = %x\n'%(a,a-int(lo,16),p))
            except Exception as e: out.write('   slot %x err %s\n'%(a,e))
            a+=8
    elif k=='sym':
        rx=re.compile(v)
        for s in currentProgram.getSymbolTable().getAllSymbols(True):
            if rx.search(s.getName()): out.write('   %x %s\n'%(off(s.getAddress()),s.getName()))
out.close()
