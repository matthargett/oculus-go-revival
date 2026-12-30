import sys,struct
sys.path.insert(0,'tools2'); sys.path.insert(0,'tools')
import anal2
def rol(x,n): n%=32; return ((x<<n)|(x>>(32-n)))&0xffffffff
def h(s,x=0):
    for c in s.lower().encode(): x=(c ^ rol(x,5))&0xffffffff
    return x
P='ro.vendor.qcom.adreno.qgl.'
print(len(P),'%08x'%h(P))
R='work/'
for name,path,tbl,n,seed in (('384',R+'v384/vulkan.msm8996.so',0x176110,443,0),('502c',R+'trawl/set_502_3b5766d_fp3/vulkan.adreno.so',0x141280,0x213,0x425534b3)):
    b=anal2.Bin(path); o=b.off(tbl); H=[struct.unpack_from('<I',b.data,o+100*i)[0] for i in range(n)]
    for nm in sys.argv[1:] or ['DebugProcess']:
        x=h(P+nm,seed); print(name,nm,'%08x'%x, x in H, H.index(x) if x in H else None, 'bare-name hash %08x'%h(nm,seed))
