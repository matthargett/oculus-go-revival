# postScript: linearly disassemble any undefined 4-byte slots in executable blocks (switch case bodies not reached by flow)
from ghidra.app.cmd.disassemble import DisassembleCommand
from ghidra.program.model.address import AddressSet
mem=currentProgram.getMemory(); listing=currentProgram.getListing(); n=0
for blk in mem.getBlocks():
    if not blk.isExecute() or blk.getName()=='.plt': continue
    a=blk.getStart(); end=blk.getEnd()
    while a.compareTo(end)<0:
        cu=listing.getCodeUnitAt(a)
        if listing.getInstructionAt(a) is None and listing.getDefinedDataAt(a) is None:
            cmd=DisassembleCommand(a,None,True); cmd.applyTo(currentProgram,monitor); n+=1
            ins=listing.getInstructionAt(a)
            a=a.add(4)
        else:
            cu=listing.getCodeUnitContaining(a)
            a=a.add(max(4,cu.getLength() if cu is not None else 4))
print("post: linear disassembly starts",n)
