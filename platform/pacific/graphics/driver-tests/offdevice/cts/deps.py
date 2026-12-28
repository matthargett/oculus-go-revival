# SPDX-License-Identifier: Apache-2.0
import sys, re
idx, want = sys.argv[1], sys.argv[2:]
pk = {}
for block in open(idx, encoding='utf8', errors='replace').read().split('\n\n'):
    d = {}
    for line in block.split('\n'):
        if ':' in line and not line.startswith(' '):
            k, v = line.split(':', 1); d[k] = v.strip()
    if 'Package' in d: pk[d['Package']] = d
seen, todo = {}, list(want)
while todo:
    n = todo.pop()
    if n in seen or n not in pk: 
        if n not in pk and n not in seen: print('# missing', n, file=sys.stderr)
        continue
    seen[n] = pk[n]
    for dep in re.split(r',\s*', pk[n].get('Depends', '')):
        dep = dep.split('|')[0].strip().split(' ')[0]
        if dep: todo.append(dep)
for n, d in sorted(seen.items()):
    print(n, d['Version'], d['Size'], d['Filename'])
