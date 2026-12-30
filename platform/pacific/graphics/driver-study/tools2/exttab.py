# Extract the extension-name pointer table (contiguous relocated pointers to "VK_*" strings) from a blob.
import sys,struct,re,json
sys.path.insert(0,"work/tools2"); sys.path.insert(0,"work/tools")
import anal2,anal
def table(path):
    b=anal.Bin(path)
    ptrs={o:b.cstr(a,100) for o,a in b.relptr.items()}
    vk={o:s for o,s in ptrs.items() if s and re.match(r'VK_[A-Z]+_[a-z0-9_A-Z]+$',s)}
    # longest run with stride 8
    best=[]; 
    for o in sorted(vk):
        if o-8 in vk: continue
        run=[]; x=o
        while x in vk: run.append((x,vk[x])); x+=8
        if len(run)>len(best): best=run
    return b,best
if __name__=='__main__':
    out={}
    for p in sys.argv[2:]:
        b,t=table(p); out[p]=[(hex(o),s) for o,s in t]
        print('==',p,'table @%x n=%d'%(t[0][0],len(t)))
    json.dump(out,open(sys.argv[1],'w'),indent=0)
