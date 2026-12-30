# Generates (does not apply) trampoline patch bytes for the three unchecked per-set loops in the 384 flush; verifies by disassembly.
import struct,sys
from capstone import Cs, CS_ARCH_ARM64, CS_MODE_ARM
md=Cs(CS_ARCH_ARM64,CS_MODE_ARM)
P='work/v384/vulkan.msm8996.so'
d=open(P,'rb').read(); w=lambda a: struct.unpack_from('<I',d,a)[0]
def b(frm,to): off=(to-frm)//4; assert -(1<<25)<=off<(1<<25); return 0x14000000|(off&0x3ffffff)
def cbnz(rt,frm,to): off=(to-frm)//4; return 0xB5000000|((off&0x7ffff)<<5)|rt
def rt31(x): return (x&~31)|31
def dis(words,a): return ['%x: %08x  %s %s'%(i.address,struct.unpack('<I',i.bytes)[0],i.mnemonic,i.op_str) for i in md.disasm(b''.join(struct.pack('<I',x) for x in words),a)]
cave=0x175aa0
print('cave region 0x175aa0..0x176000 all zero in file:', d[0x175aa0:0x176000]==bytes(0x560))
out=[]
def site(name,at,reg,zero_stores,skip_to,resume):
    global cave
    orig=w(at)
    tr=[cbnz(reg,cave,cave+4*(len(zero_stores)+2))]+zero_stores+[b(cave+4*(len(zero_stores)+1),skip_to),orig,b(cave+4*(len(zero_stores)+3),resume)]
    print('\n%s: site 0x%x original %s  (%s)'%(name,at,struct.pack('<I',orig).hex(),dis([orig],at)[0].split('  ')[1]))
    print('  replace 4 bytes at file offset 0x%x with %s  (%s)'%(at,struct.pack('<I',b(at,cave)).hex(),dis([b(at,cave)],at)[0].split('  ')[1]))
    print('  cave at file offset 0x%x, %d bytes: %s'%(cave,4*len(tr),b''.join(struct.pack('<I',x) for x in tr).hex()))
    for l in dis(tr,cave): print('     ',l)
    cave+=4*len(tr)
# loop 1: f0870 ldr x22,[x8],#8 ; f0874 ldr w0,[x22,#0x444]  ; counts stored via stur w21,[x1,#-0x18] (f0888) and str w3,[x1] (f08b0); continue at f08c8
site('loop1',0xf0874,22,[rt31(w(0xf0888)),rt31(w(0xf08b0))],0xf08c8,0xf0878)
# loop 2: f097c ldr x27,[x13],#8 ; f0980 ldr w7,[x27,#0x450] ; count stored str w4,[x11] (f098c); continue at f09a4
site('loop2',0xf0980,27,[rt31(w(0xf098c))],0xf09a4,0xf0984)
# loop 3: f09d4 ldr x2,[x17],#8 ; f09d8 ldr w24,[x2,#0x444] ; count stored str w27,[x0] (f09ec); continue at f0a04
site('loop3',0xf09d8,2,[rt31(w(0xf09ec))],0xf0a04,0xf09dc)
print('\ncontext check:')
for a in (0xf0870,0xf0888,0xf08b0,0xf08c8,0xf097c,0xf098c,0xf09a4,0xf09d4,0xf09ec,0xf0a04):
    print('  ',dis([w(a)],a)[0])
print('total cave bytes used: %d (0x175aa0..0x%x)'%(cave-0x175aa0,cave))
