# Generates (does not apply) candidate patch bytes; verifies by disassembly only.
import struct,sys
from capstone import Cs, CS_ARCH_ARM64, CS_MODE_ARM
md=Cs(CS_ARCH_ARM64,CS_MODE_ARM)
def dis(b,a): return ['%x: %s  %s %s'%(i.address,i.bytes.hex(),i.mnemonic,i.op_str) for i in md.disasm(b,a)]
def cbz(sf,rt,frm,to): 
    off=(to-frm)//4; assert -(1<<18)<=off<(1<<18)
    return (0xB4000000 if sf else 0x34000000)|((off&0x7ffff)<<5)|rt
def show(path,start,n,new):
    d=open(path,'rb').read(); old=d[start:start+4*n]
    print(path.split('/')[-2], 'file offset 0x%x (== vaddr), %d bytes'%(start,4*n))
    print(' original :',old.hex()); [print('   ',l) for l in dis(old,start)]
    nb=b''.join(struct.pack('<I',w) for w in new)
    print(' patched  :',nb.hex()); [print('   ',l) for l in dis(nb,start)]
    return old,nb
O='work/v384/vulkan.msm8996.so'; N='work/v415/vulkan.msm8996.so'
d=open(O,'rb').read(); w=lambda a: struct.unpack_from('<I',d,a)[0]
# OLD f0fb8..f0fcc
new=[ (w(0xf0fb8)&~31)|4,           # ldr x4,[x17,x14]
      w(0xf0fbc),                   # ldr w6,[x1,#0xc]
      cbz(1,4,0xf0fc0,0xf104c),     # cbz x4, next-set
      (w(0xf0fc0)&~(31<<5))|(4<<5), # ldr w9,[x4,x22,lsl#2]
      w(0xf0fc4),                   # add w7,w6,w5
      cbz(0,6,0xf0fcc,0xf1038) ]    # cbz w6, f1038 (replaces cmp w5,w7 ; b.hs)
show(O,0xf0fb8,6,new)
d=open(N,'rb').read()
new=[ w(0xf4ffc), w(0xf5000), cbz(1,0,0xf5004,0xf5090), w(0xf5004), cbz(0,7,0xf500c,0xf5080), w(0xf5008) ]
show(N,0xf4ffc,6,new)
