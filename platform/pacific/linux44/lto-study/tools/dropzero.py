#!/usr/bin/env python3
"""Drop profile records whose counters are all zero.
usage: dropzero.py IN.proftext OUT.proftext
A function that never ran then has no record, so the compiler leaves it
as it would be without a profile instead of marking it cold."""
import sys
src = open(sys.argv[1]).read().split('\n\n')
head, recs = src[0], src[1:]
# the first chunk holds the header lines followed by the first record
hl = head.split('\n')
i = next(n for n, l in enumerate(hl) if not l.startswith('#') and not l.startswith(':'))
recs.insert(0, '\n'.join(hl[i:])); head = '\n'.join(hl[:i])
kept = dropped = 0
out = [head]
for r in recs:
    ls = [l for l in r.split('\n') if l]
    if not ls: continue
    try:
        k = ls.index('# Counter Values:'); n = int(ls[ls.index('# Num Counters:') + 1])
    except ValueError:
        out.append(r); kept += 1; continue
    if any(int(x) for x in ls[k + 1:k + 1 + n]): out.append(r); kept += 1
    else: dropped += 1
open(sys.argv[2], 'w').write('\n\n'.join(out) + '\n')
print('kept', kept, 'dropped', dropped)
