# decall.py <outfile> : decompile every function, write C with address headers
from ghidra.app.decompiler import DecompInterface
from ghidra.util.task import ConsoleTaskMonitor
args=getScriptArgs()
base=currentProgram.getImageBase().getOffset()
di=DecompInterface(); di.openProgram(currentProgram)
out=open(args[0],'w'); n=0; bad=0
fm=currentProgram.getFunctionManager()
for f in fm.getFunctions(True):
    if f.isThunk() or f.isExternal(): continue
    ea=f.getEntryPoint().getOffset()-base
    try:
        r=di.decompileFunction(f,90,ConsoleTaskMonitor())
        df=r.getDecompiledFunction()
        if df is None:
            out.write('\n/*@@ %x %s FAILED %s */\n'%(ea,f.getName(),r.getErrorMessage())); bad+=1; continue
        out.write('\n/*@@ %x %s size %d */\n'%(ea,f.getName(),f.getBody().getNumAddresses()))
        out.write(df.getC())
    except Exception as e:
        out.write('\n/*@@ %x EXC %s */\n'%(ea,e)); bad+=1
    n+=1
    if n%200==0: out.flush()
out.close()
print('decall: %d functions, %d failed'%(n,bad))
