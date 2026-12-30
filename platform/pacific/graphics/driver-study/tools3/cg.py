# cg.py dec.c regex [ctx] : grep decompiled corpus, print function header + matching lines
import re,sys
pat=re.compile(sys.argv[2]); ctx=int(sys.argv[3]) if len(sys.argv)>3 else 0
cur=None; lines=open(sys.argv[1]).read().split('\n'); shown=None
for i,l in enumerate(lines):
    if l.startswith('/*@@'): cur=l; continue
    if pat.search(l):
        if shown!=cur: print(cur); shown=cur
        for j in range(max(0,i-ctx),min(len(lines),i+ctx+1)): print('  %6d: %s'%(j,lines[j][:170]))
        if ctx: print('  --')
