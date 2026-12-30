# SPDX-License-Identifier: Apache-2.0
# Summarise bindseq result files as one table. usage: table.py <label=file>...
import re,sys
cols=[]; rows={}; order=[]
for a in sys.argv[1:]:
    label,path=a.split('=',1); cols.append(label)
    try: text=open(path,errors='replace').read()
    except OSError: continue
    for m in re.finditer(r'^case (\S+)\s+mode=\S+ result=(.*?) \| ',text,re.M):
        name,res=m.group(1),m.group(2)
        s=re.match(r'signal (\d+) addr=(\S+) pc=(\S+)',res)
        if s: cell='FAULT sig %s %s'%(s.group(1),s.group(3).replace('vulkan.msm8996.so','vk'))
        elif res.startswith('WRONG') or res.startswith('ok'): cell='completed'
        else: cell=res[:40]
        if name not in rows: rows[name]={}; order.append(name)
        rows[name][label]=cell
w=max(len(c) for c in cols+['completed','FAULT sig 11 vk+0xf0fc0'])
print('%-5s '%'case'+' '.join('%-*s'%(w,c) for c in cols))
for n in order: print('%-5s '%n+' '.join('%-*s'%(w,rows[n].get(c,'-')) for c in cols))
