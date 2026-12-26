# preScript: disable the slow decompiler-driven analyzers
opts=currentProgram.getOptions("Analyzers")
for n in ("Decompiler Switch Analysis","Decompiler Parameter ID","Call Convention ID","Stack","DWARF","Demangler GNU","Non-Returning Functions - Discovered","Aggressive Instruction Finder"):
    try:
        if n in ("Demangler GNU",): continue
        opts.setBoolean(n, False)
    except Exception as e: print("opt fail",n,e)
