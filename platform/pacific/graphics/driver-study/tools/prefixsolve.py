import sys
target=int(sys.argv[1],16)
cs=[ord(c) for c in 'abcdefghijklmnopqrstuvwxyz0123456789._-']
rotr=lambda h,n:((h>>n)|(h<<(32-n)))&0xffffffff
res=[]
def dfs(h,rem,acc):
    # h = hash of first `rem` chars; must fit in 5*(rem-1)+7 bits (no wrap for rem<=6)
    if rem==0:
        if h==0: res.append(''.join(map(chr,reversed(acc))))
        return
    if h>>(5*(rem-1)+7): return
    for c in cs:
        if (h^c)&0x1f: continue
        dfs(rotr(h^c,5),rem-1,acc+[c])
for n in range(1,7): dfs(target,n,[])
print(res)
