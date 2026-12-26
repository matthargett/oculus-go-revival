import sys
target=int(sys.argv[1],16); L=int(sys.argv[2])
words='debug vendor persist sys ro qgl vk vulkan adreno gfx qcom qti config settings setting dev driver graphics gpu hw egl gles test override overrides ext extension extensions enable feature features log vkdev msm hwui profiler scope kgsl opt cfg app internal option options prop property properties tweak tweaks registry reg key keys value drv lib adrenovk qglinternal user system device physical instance data misc tmp local sf hal gl vk1 a5x a6x render debugging dbg param params var vars control ctl mode set env'.split()
enc=[(w,w.encode()) for w in words]
found=[]
def step(h,bs):
    for c in bs: h=(c^(((h<<5)|(h>>27))&0xffffffff))
    return h
def dfs(h,ln,acc,sep):
    if ln==L:
        if h==target: found.append(sep.join(acc)+sep)
        return
    for w,b in enc:
        n=ln+len(b)+1
        if n>L: continue
        dfs(step(h,b+sep.encode()),n,acc+[w],sep)
for sep in '._': dfs(0,0,[],sep)
print(found)
